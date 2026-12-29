// s_link.c: Head to head in flight (s_link.h): the packets, the targets of a
// match, and the score. The serial port underneath is i_serial.c.
//
// A packet is 12 bytes and 9 more for each record:
//
//   byte 0   what kind it is: how many records it has (kPktTypeTable), and
//            in bit 0 whether it was sent unasked and is not an answer
//   1..9     the sender's aircraft: x, y and z as words, then the pitch,
//            heading and roll in 256ths of a circle
//   records  up to 4
//   last 2   the CRC of all that
//
// Of the aircraft's y, bit 15 is set with the gear down and bit 14 with a lock
// on the receiver. Bit 7 of the pitch is flipped while stealth is on. From
// 0xffed up, y is a message instead:
//
//   0xfff1..0xfff6  I have heard that you died
//   0xfff8          I have dropped a flare
//   0xfff9          I have dropped chaff
//   0xfffa..0xfffe  I died, with 4 to 0 lives left before this one is taken
//   0xffff          I have landed after the last target
//
// A record is a missile in flight, with its x, y, z, pitch, heading and weapon
// slot. Bit 15 of y is set on the first packet after its launch. If bit 7 of
// the slot is set, it is a hit:
//
//   x        0 for a hit on the receiver, or the Entity address of what was hit
//   y        the sender's hits so far (own_hit_tally)
//   z        the damage
//   pitch    bit 5 is 0 for the first hit on the receiver and 1 for later ones

#include "s_link.h"

#include "cockpit.h"
#include "m_math.h"
#include "m_segments.h"
#include "m_sfx.h"
#include "m_script.h"
#include "retal.h"
#include "i_serial.h"
#include "s_combat.h"
#include "s_condition.h"
#include "s_entity.h"
#include "s_objects.h"
#include "s_player.h"
#include "s_local.h"
#include "s_panelmsg.h"
#include "s_sortie.h"

enum {
  // The size of a record, and of a packet with four of them.
  kPacketNodeBytes = 9,
  kPacketMaximumLength = 48
};

HeadToHeadState g_head_to_head;

// An Entity as the packets see it. This is not a record of its own: it lies
// over an Entity (s_entity.h), so its layout has to follow that one. x, y and z
// are the payloads. A missile that has hit something stays on hit_report_list
// with the hit in these fields, until the opponent has it.
#pragma pack(push, 1)
typedef struct HeadToHeadWireView {
  uint8_t links[0x0c];
  // Of a hit, bit 7 says that it has been sent.
  uint8_t event_code;
  uint8_t unused_0d;
  uint16_t payload_0;  // x, or 0 or the Entity that was hit
  uint16_t fraction_10;
  uint16_t payload_1;  // y, or our hits so far
  uint16_t fraction_14;
  uint16_t payload_2;  // z, or the damage
  uint8_t view[0x0c];
  // The angles, as table angles.
  uint16_t wire_pitch;
  uint16_t wire_heading;
  uint16_t wire_roll;
  uint8_t model_draw_hp_class[8];
  uint8_t state_flags;
  uint8_t runtime[0x16];
  // 0xff on a missile that has not been sent yet.
  uint8_t packet_flags;
} HeadToHeadWireView;
#pragma pack(pop)
typedef HeadToHeadWireView *WireViewPtr;

#define WIRE(entity) ((WireViewPtr)(entity))
// The high bytes of the pitch and of y, which are read by themselves.
enum {
  kWirePitchHigh = 0x25,
  kWirePayload1High = 0x13
};
#define WIRE_BYTE(entity, offset) (((EntityBytePtr)(entity))[offset])

// Two tables of five. The first is a packet's type byte, for 0 to 4 records.
// The second is its length, but the other way round, for 4 to 0 records. More
// than four records never happen: missiles in flight and hits to report come
// from one pool of four at most.
static const uint8_t kPacketTables[10] = {
    0x86, 0x8e, 0xc2, 0xc6, 0xe2,   // the type for 0, 1, 2, 3 and 4 records
    48, 39, 30, 21, 12};  // the length for 4, 3, 2, 1 and 0 records
#define kPktTypeTable kPacketTables
#define kPktLenTable (kPacketTables + 5)

// The packet being built or read. One buffer serves for both, so a packet has
// to be used up before the answer is built.
static uint8_t g_packet[kPacketMaximumLength];

// A target of a match.
typedef struct HeadToHeadTarget {
  uint16_t target_class;  // class, x and z: exactly those of the object in the
  uint16_t target_x;      // scene. x and z count from the map's south-west
  uint16_t target_z;      // corner here, not from its middle
  uint8_t type_index;     // its name in MissionObjectNamePool
} HeadToHeadTarget;

// asm: ShowNextHeadToHeadTarget cfde..d18d
static const HeadToHeadTarget kHeadToHeadTargets[22] = {
    {0x002a, 0x4a14, 0x6b18,  0},  //  1  runway in 4C
    {0x0023, 0x5350, 0x88f4,  1},  //  2  bridge in 5C
    {0x0030, 0x6d24, 0x991c,  2},  //  3  radar site in 5D
    {0x0022, 0x4ed7, 0xf09e,  3},  //  4  hospital in 8C
    {0x0008, 0xb1a0, 0xf238,  1},  //  5  bridge in 8F
    {0x0011, 0xd7e0, 0x8d80,  4},  //  6  control tower in 5G
    {0x0023, 0xd2e8, 0x50b8,  1},  //  7  bridge in 3G
    {0x0062, 0x8e90, 0x0e60,  5},  //  8  enemy headquarters in 1E
    {0x0017, 0x57d4, 0x1066,  6},  //  9  tank factory in 1C
    {0x0018, 0x522c, 0x0ca6,  7},  // 10  small factory in 1C
    {0x0058, 0x4c3c, 0x6dc0,  4},  // 11  control tower in 4C
    {0x0011, 0xb430, 0x2950,  4},  // 12  control tower in 2F
    {0x003f, 0xce80, 0x8760,  8},  // 13  SAM site in 5G
    {0x0024, 0xd770, 0x8fe4,  9},  // 14  hangar in 5G
    {0x004a, 0x4b57, 0xf27e, 10},  // 15  central tower in 8C
    {0x0054, 0x8246, 0x8db1, 11},  // 16  tank in 5E
    {0x005f, 0x0fa0, 0x7c79, 12},  // 17  train in 4A
    {0x0028, 0x18a0, 0xb12e, 13},  // 18  landing craft in 6A
    {0x0028, 0xb740, 0xc08b, 13},  // 19  landing craft in 7F
    {0x0060, 0x496f, 0xf7a8, 14},  // 20  truck in 8C
    {0x0054, 0x50c2, 0x1622, 11},  // 21  tank in 1C
    {0x0060, 0xd2e0, 0x103f, 14}   // 22  truck in 1G
};

// asm: ShowNextHeadToHeadTarget cfde..d18d
// The fifteen sets of five targets, one to a line. The numbers count the table
// above from 1.
static const uint8_t kHeadToHeadTargetSelect[kHeadToHeadTargetSetCount *
                                             kHeadToHeadTargetsPerMatch] = {
     2, 19, 14, 21,  8,  // 0
    17, 15,  5, 12, 22,  // 1
     1,  2,  3, 16, 13,  // 2
    11,  9,  7, 20, 18,  // 3
    18,  4, 16, 10,  7,  // 4
     2, 15,  6, 19,  5,  // 5
     3,  1, 21, 10,  2,  // 6
    11, 14, 17, 12, 20,  // 7
    18, 15, 10,  8,  9,  // 8
    17, 12, 14,  6, 10,  // 9
     2,  1,  4, 17, 11,  // 10
     1, 19, 15, 20,  9,  // 11
    11,  8,  9, 21, 10,  // 12
     7,  6, 16,  8, 12,  // 13
     2,  4, 22,  5,  3   // 14
};

// asm: ShowNextHeadToHeadTarget cfde..d18d
// The names of the kinds of target, by type_index.
static const uint8_t MissionObjectNamePool[] =
    "RUNWA\xd9"            // 0
    "BRIDG\xc5"            // 1
    "RADAR SIT\xc5"        // 2
    "HOSPITA\xcc"          // 3
    "CONTROL TOWE\xd2"     // 4
    TEXT_VM_ENEMY "H\xd1"  // 5
    "TANK FACTOR\xd9"      // 6
    "SMALL FACTOR\xd9"     // 7
    "SAM SIT\xc5"          // 8
    "HANGA\xd2"            // 9
    "CENTRAL TOWE\xd2"     // 10
    "TAN\xcb"              // 11
    "TRAI\xce"             // 12
    "LANDING CRAF\xd4"     // 13
    "TRUC\xcb";            // 14

// asm: ShowNextHeadToHeadTarget cfde..d18d
void ShowNextHeadToHeadTarget(void) {
  const HeadToHeadTarget *target;
  const uint8_t *name;
  uint16_t grid_ref;
  uint16_t index;

  index = (uint8_t)((uint8_t)(g_head_to_head.target_set << 2) +
                    g_head_to_head.target_set + g_head_to_head.target_index);
  target = &kHeadToHeadTargets[kHeadToHeadTargetSelect[index] - 1];
  MissionSetHeadToHeadTarget(target->target_class, (target->target_x ^ 0x8000),
                             (target->target_z ^ 0x8000));
  grid_ref = EncodeSectorCode(
      ((target->target_z & 0xff00u) | (target->target_x >> 8)));
  PanelMessagePool[kTargetMessageGridRef] = grid_ref;
  PanelMessagePool[kTargetMessageGridRef + 1] = grid_ref >> 8;
  // Copy the name into the message, up to and with its last character, which
  // has bit 7 set.
  name = TextVmSkipChunks(MissionObjectNamePool, target->type_index);
  index = 0;
  do {
    PanelMessagePool[kTargetMessageName + index] = name[index];
  } while ((name[index++] & 0x80) == 0 && index < kTargetMessageNameBytes);
  ++g_head_to_head.target_index;
}

// asm: ReportMissileHitToPeer d18d..d209
void UpdateHeadToHeadScoreDigits(void) {
  // Of either count, the high byte is hits on targets and the low byte hits on
  // anything else. Swapping the opponent's makes the sum's high byte our score.
  // Over 99 the first character is no longer a digit.
  uint16_t peer = g_head_to_head.peer_hit_tally;
  uint16_t sum = ((peer << 8) | (peer >> 8)) + g_head_to_head.own_hit_tally;
  uint8_t him = sum;
  uint16_t you = HiU8(sum);

  PanelMessagePool[kScoreMessageDigitsHim] = '0' + him / 10;
  PanelMessagePool[kScoreMessageDigitsHim + 1] = '0' + him % 10;
  PanelMessagePool[kScoreMessageDigitsYou] = '0' + you / 10;
  PanelMessagePool[kScoreMessageDigitsYou + 1] = '0' + you % 10;
}

// asm: ReportMissileHitToPeer d18d..d209
// If the score has changed, shows it for 2 seconds.
static void AnnounceScoreChange(uint16_t change) {
  if (change == 0) {
    return;
  }
  PostPanelMessageAndForceRepaint(kPanelMessageScoreChanged, SECONDS(2));
  UpdateHeadToHeadScoreDigits();
}

// asm: ReportMissileHitToPeer d18d..d209
void ReportMissileHitToPeer(EntityPtr missile, EntityPtr hit,
                            int16_t damage_strength) {
  WireViewPtr wire = WIRE(missile);
  uint16_t change = 0;

  wire->payload_2 = damage_strength;
  wire->event_code = 0;
  if (g_scene.groups[kSceneGroupAiFighter].entity_list == hit) {
    // A hit on the opponent. The receiver goes by whether it was the first
    // (ApplyPeerNode).
    WIRE_BYTE(missile, kWirePitchHigh) = g_head_to_head.peer_hit;
    g_head_to_head.peer_hit = 1;
    wire->payload_0 = 0;
    return;
  }
  wire->payload_0 = EntityLinkOf(hit);
  if ((g_combat.hit_class_scores & 1) != 0) {
    change = 1;
    if (MissionHeadToHeadTargetX() == (uint16_t)hit->pos.x.i &&
        MissionHeadToHeadTargetZ() == (uint16_t)hit->pos.z.i) {
      change = 0x0100;
    }
    // The cue after it is for anything that was not the target.
    PlayEventCueGated(kSfxCueHitTarget + (uint8_t)change);
  }
  g_head_to_head.own_hit_tally = (g_head_to_head.own_hit_tally + change);
  wire->payload_1 = g_head_to_head.own_hit_tally;
  AnnounceScoreChange(change);
}

// Writes an Entity's position, pitch and heading to the packet. The two top
// bits of `flags` take the place of y's, which an altitude never needs.
static uint8_t *SerializeNodeToPacket(uint8_t *out, EntityPtr node,
                                      uint8_t flags) {
  WireViewPtr wire = WIRE(node);
  uint16_t payload_1 = wire->payload_1;

  payload_1 = (payload_1 & 0x3fff) | ((uint16_t)(flags & 0xc0) << 8);
  StoreLe16(out, wire->payload_0);
  StoreLe16(out + 2, payload_1);
  StoreLe16(out + 4, wire->payload_2);
  out[6] = wire->wire_pitch >> 3;
  out[7] = wire->wire_heading >> 3;
  return out + 8;
}

// Reads what SerializeNodeToPacket wrote. The top bits of y become ones again,
// since y is negative in the air, and their byte is returned.
static uint8_t DeserializeNodeFromPacket(EntityPtr node, const uint8_t *in) {
  WireViewPtr wire = WIRE(node);
  uint16_t payload_1 = LoadLe16(in + 2);

  wire->payload_0 = LoadLe16(in);
  wire->payload_1 = payload_1 | 0xc000;
  wire->payload_2 = LoadLe16(in + 4);
  wire->wire_pitch = (uint16_t)in[6] << 3;
  wire->wire_heading = (uint16_t)in[7] << 3;
  return payload_1 >> 8;
}

// asm: TickHeadToHeadPackets cc8c..cfb3
// Moves the opponent's aircraft to where the packet says, and acts on the
// message in it, if there is one. Returns where the records begin.
static inline const uint8_t *ApplyPeerAircraft(const uint8_t *in) {
  EntityPtr peer = g_scene.groups[kSceneGroupAiFighter].entity_list;
  WireViewPtr wire = WIRE(peer);
  int16_t altitude = peer->pos.y.i;
  uint16_t raw_high;
  uint8_t stealth;

  raw_high = DeserializeNodeFromPacket(peer, in);
  in += 8;
  // A pitch is never beyond straight up or down, so two of its bits are always
  // alike. If they are not, the sender has flipped one of them, which means
  // stealth.
  stealth = WIRE_BYTE(peer, kWirePitchHigh) & 6;
  if (stealth == 2 || stealth == 4) {
    WIRE_BYTE(peer, kWirePitchHigh) ^= 4;
    stealth = 0xff;
  }
  g_head_to_head.peer_stealth_state = stealth;
  // The gear, and whether the opponent has us locked.
  wire->state_flags = (wire->state_flags & 0xfe) | (raw_high >> 7);
  g_scene.enemy_has_lock = (raw_high >> 6) & 1;
  wire->wire_roll = (uint16_t)*in++ << 3;
  g_head_to_head.rx_event_opcode = 0;
  if (wire->payload_1 > 0xffec) {
    uint8_t command = wire->payload_1;

    peer->pos.y.i = altitude;
    if (command <= 0xf6) {
      // The opponent confirms our death. It counts only if it is for the life
      // that we are losing now.
      if ((uint8_t)(~command + 0x26) == PanelMessagePool[kLivesDigitChar]) {
        g_flight_exit_event |= kFlightExitPeerEcho;
      }
    } else if ((int8_t)command >= (int8_t)0xfa) {
      // The opponent has died. Below '0' that was the last life. The match is
      // then won, or lost if the opponent landed after the last target.
      EntityPtr missile;
      uint8_t lives = ~command + 0x2e;

      g_head_to_head.rx_event_opcode = command;
      PanelMessagePool[kPeerLivesDigitChar] = lives;
      if (lives < '0') {
        g_flight_exit_event = lives - '0';
      }
      g_head_to_head.peer_hit = 0;
      g_head_to_head.peer_stealth_state = 0;
      for (missile = g_scene.player_missile_pool.active.entity_list;
           missile != 0; missile = EntityAt(missile->next)) {
        MissileNav(missile)->target_node = 0;
      }
      PostPanelMessageAndForceRepaint(kPanelMessagePeerLifeLost, SECONDS(2));
      PlayBlastSfxAndSpawnExplosion(peer);
    } else {
      // The opponent's decoy draws off the first of our missiles that is after
      // that aircraft.
      DropDecoyFromAircraft(peer, command != 0xf8,
                            g_scene.player_missile_pool.active.entity_list);
    }
  }
  BuildEntityMatrixFromAngles(peer);
  return in;
}

// asm: TickHeadToHeadPackets cc8c..cfb3
// Acts on one record: a hit that the opponent reports, or one of the opponent's
// missiles, which `node` is made to show.
static const uint8_t *ApplyPeerNode(const uint8_t *in, EntityPtr node) {
  if ((in[8] & 0x80) != 0) {
    uint16_t payload_0 = LoadLe16(in);

    if (payload_0 == 0) {
      // A hit on us. The first hit leaves us critically damaged, and its report
      // counts only while we are not, so when it is sent again it does nothing.
      // The report of a later hit counts every time that it comes.
      if (((in[6] ^ (uint8_t)g_flight.damaged_systems_flags) & 0x20) == 0) {
        uint16_t random;

        FailRandomMfd();
        random = Random();
        g_flight.damaged_systems_flags |=
            ((random & 0xff00) | (((uint8_t)random & HiU8(random)) | 0x20));
        SpawnExplosionAtPlayer();
      }
    } else {
      // A hit on something else, which is the same Entity on both machines. The
      // opponent's count is a total and not a difference, so a report that
      // comes twice does not score twice.
      EntityPtr target = EntityAt(payload_0);
      uint16_t tally = LoadLe16(in + 2);
      uint16_t change = tally - g_head_to_head.peer_hit_tally;
      uint16_t object_class = (int16_t)(int8_t)in[8] + 0x0468;

      g_head_to_head.peer_hit_tally = tally;
      if (HiU8(change) != 0) {
        PlayEventCueGated(kSfxCuePeerHitTarget);
      } else if ((uint8_t)change != 0) {
        PlayEventCueGated(kSfxCuePeerHitOther);
      }
      DispatchImpactByClass(target, object_class);
      // The object may be in another group, but the original always names this
      // one.
      SceneApplyDamage(target, &g_scene.groups[kSceneGroupStatic],
                       LoadLe16(in + 4));
      AnnounceScoreChange(change);
    }
  } else {
    int8_t slot;

    // A missile that has just been launched, by an opponent who has us locked.
    enum {
      kWireNodeFlag = 0x80
    };

    if ((DeserializeNodeFromPacket(node, in) & kWireNodeFlag) != 0 &&
        (g_scene.enemy_has_lock & 1) != 0) {
      PlayEventCueGated(kSfxCueChime);
    }
    slot = in[8];
    node->obj_class = slot + kEntityClassAiaam;
    node->model_desc = SceneWeaponModel((uint8_t)slot)->blob.offset;
    node->roll_idx = 0;
    BuildEntityMatrixFromAngles(node);
    InsertEntityIntoSpatialTree(&g_scene.peer_missile_spatial_root, node);
  }
  return in + kPacketNodeBytes;
}

// asm: TickHeadToHeadPackets cc8c..cfb3
// Sends a packet: our aircraft, a message if there is one, our missiles, and
// the hits that the opponent does not have yet. `unprompted` is 0 for an answer
// and 1 otherwise.
static void SendPacket(uint16_t unprompted) {
  EntityPtr player = PlayerEntity();
  WireViewPtr wire = WIRE(player);
  EntityPtr node;
  int16_t altitude = player->pos.y.i;
  uint8_t *out = g_packet + 1;
  uint8_t command = g_head_to_head.rx_event_opcode;
  uint8_t has_command = 1;
  uint8_t nodes = 0;
  uint8_t flags;
  uint16_t length;

  g_head_to_head.packet_send_deadline = g_game_tick + SECONDS(1);
  // A packet has room for one message: that we know of the opponent's death, or
  // else our own death, or else a decoy.
  if (command == 0) {
    if (g_flight_exit_event != 0) {
      command = 0x37 - PanelMessagePool[kLivesDigitChar];
    } else if (g_head_to_head.pending_decoy_command != 0) {
      command = g_head_to_head.pending_decoy_command;
      g_head_to_head.pending_decoy_command = 0;
    } else {
      has_command = 0;
    }
  }
  if (has_command) {
    wire->payload_1 = (int16_t)(int8_t)(command - 9);
  }
  // The gear, and whether we have the opponent locked.
  flags = (player->flags & 1) ? 0x80 : 0;
  if (g_scene.groups[kSceneGroupAiFighter].entity_list ==
      g_combat.active_target) {
    flags |= 0x40;
  }
  out = SerializeNodeToPacket(out, player, flags);
  player->pos.y.i = altitude;
  // Stealth, in the pitch.
  if ((g_flight.panel_lamp_flags & kPanelLampStealth) != 0) {
    out[-2] ^= 0x80;
  }
  *out++ = wire->wire_roll >> 3;
  // Our missiles. Each is marked as new once.
  for (node = g_scene.player_missile_pool.active.entity_list; node != 0;
       node = EntityAt(node->next)) {
    WireViewPtr missile = WIRE(node);
    uint8_t packet_flags = missile->packet_flags;

    ++nodes;
    missile->packet_flags = 0;
    out = SerializeNodeToPacket(out, node, packet_flags);
    *out++ = node->obj_class - kEntityClassAiaam;
  }
  // The hits. Each stays on the list, marked as sent, until an answer comes.
  for (node = g_scene.hit_report_list; node != 0; node = EntityAt(node->next)) {
    WireViewPtr hit = WIRE(node);
    uint16_t class_byte;

    ++nodes;
    out = SerializeNodeToPacket(out, node, WIRE_BYTE(node, kWirePayload1High));
    class_byte = (uint8_t)(node->obj_class - (kEntityClassAiaam - 0x80));
    *out++ = class_byte;
    hit->event_code = class_byte;
  }
  g_packet[0] = kPktTypeTable[nodes] | unprompted;
  length = out - g_packet;
  StoreLe16(out, CalculateCRC16(g_packet, length));
  SendSerialBuffer(g_packet, (length + 2));
}

// asm: TickHeadToHeadPackets cc8c..cfb3
void TickHeadToHeadPackets(void) {
  if (!IS_HEAD_TO_HEAD(g_current_mission_id)) {
    return;
  }
  for (;;) {
    uint8_t read = g_serial_link.rx_read;
    uint8_t available = g_serial_link.rx_write - read;
    uint8_t residue;
    uint16_t length;
    uint16_t index;
    const uint8_t *in;

    if (available == 0) {
      break;
    }
    // Skip to a byte that can start a packet.
    for (;;) {
      uint8_t type = g_serial_link.rx_ring[read];

      g_packet[0] = type;
      for (index = 0; index < 5; ++index) {
        if (kPktTypeTable[index] == (uint8_t)(type & 0xfe)) {
          break;
        }
      }
      if (index < 5) {
        break;
      }
      ++read;
      g_serial_link.rx_read = read;
      if (--available == 0) {
        return;
      }
    }
    // Is all of it here yet? If its CRC is wrong, look for the next one, from
    // the byte after this one's first.
    residue = 4 - index;
    g_head_to_head.rx_packet_scan_residue = residue;
    length = kPktLenTable[residue];
    if ((uint8_t)(g_serial_link.rx_write - read) < length) {
      break;
    }
    ++read;
    g_serial_link.rx_read = read;
    for (index = 1; index < length; ++index) {
      g_packet[index] = g_serial_link.rx_ring[read++];
    }
    if (CalculateCRC16(g_packet, (length - 2)) !=
        LoadLe16(g_packet + length - 2)) {
      continue;
    }
    g_serial_link.rx_read = read;
    // An answer means that our last packet has arrived, so the hits in it need
    // not be sent again. Their missiles are free again.
    if ((g_packet[0] & 1) == 0) {
      EntityPtr node = g_scene.hit_report_list;

      while (node != 0 && (WIRE(node)->event_code & 0x80) != 0) {
        EntityPtr next = EntityAt(node->next);

        node->next = EntityLinkOf(g_scene.player_missile_pool.free_list);
        g_scene.player_missile_pool.free_list = node;
        node = next;
      }
      g_scene.hit_report_list = node;
    }
    in = ApplyPeerAircraft(g_packet + 1);
    // The opponent's missiles are put in the world afresh with every packet.
    // While there is any record, the launch lamp is on.
    g_combat.missile_launch_alert = 0;
    g_scene.peer_missile_spatial_root = 0;
    index = (uint8_t)(4 - g_head_to_head.rx_packet_scan_residue);
    if (index != 0) {
      EntityPtr node = g_scene.peer_missile_free_list;

      do {
        in = ApplyPeerNode(in, node);
        node = EntityAt(node->next);
      } while (--index != 0);
      ++g_combat.missile_launch_alert;
    }
    SendPacket(0);
    return;
  }
  // Nothing to answer. After a second of that, send anyway.
  if (SubI16(g_game_tick, g_head_to_head.packet_send_deadline) < 0) {
    return;
  }
  SendPacket(1);
}
