// r_render3d.h: The 3-D renderer: which Entities the camera sees, in what
// order to draw them, and how to draw the model of one.
//
// A frame takes two steps. The cull looks at every Entity near the camera
// and works out where it is as seen from there (Entity.view). Those in view
// have passed and go into the pass tree, sorted by depth. The draw then
// paints the pass tree from the farthest Entity to the nearest, so that
// near ones cover far ones, each through the draw routine stored in it.
//
// In the camera's space x grows to the right, y down and z away from the
// camera, and z is called the depth. All three are at half scale, because
// the matrix elements are Fp1_15 (m_value.h): a depth of 400 is 800 units,
// or 3200 feet.
//
// How a model looks depends on its depth (GeometrySelectLod). Far away it
// is one pixel, then a 2 x 2 dot. Nearer, it is one of up to four meshes,
// from coarse to detailed. A mesh is a list of vertices followed by its face
// stream, a small byte code that draws the circles, lines and faces between
// them and can skip or include parts (RunMeshFaceStream).
//
// Before the face stream runs, a front end turns the vertices from the
// model's axes to the camera's. The far front end also divides each by its
// depth, which gives its place on the screen. A vertex behind the camera has
// no such place, so a mesh that may reach that far goes through the near
// front end instead. That one leaves the vertices in the camera's space, and
// each face is cut off at the near plane as it is drawn. The near plane is
// at depth 32, which is 64 units (256 feet) in front of the camera.
#ifndef RETAL_R_RENDER3D_H
#define RETAL_R_RENDER3D_H

#include <stdint.h>

#include "retal.h"
#include "m_value.h"
#include "v_video.h"
#include "s_entity.h"

enum {
  kRendererMaxVertices = 200,
  kRendererMaxPolygonVertices = 16
};

// A vertex of a mesh from the near front end: its position in the camera's
// space. The record is split into two halves of six bytes in two arrays,
// because a face stream names a vertex by six times its number. That offset
// must find a vertex in either array, and a ProjectedVertex too.
// (ViewVertex.)
#pragma pack(push, 1)
typedef struct ViewVertexPrimary {
  int32_t x;      // 8 fraction bits
  int16_t depth;  // the whole part
} ViewVertexPrimary;

typedef struct ViewVertexSecondary {
  int32_t y;  // 8 fraction bits
  uint8_t unused;
  uint8_t depth_fraction;
} ViewVertexSecondary;
#pragma pack(pop)

typedef struct ViewVertexScratch {
  ViewVertexPrimary primary[kRendererMaxVertices];
  ViewVertexSecondary secondary[kRendererMaxVertices];
} ViewVertexScratch;

// The renderer's working state.
typedef struct Renderer {
  // The camera's matrix, and the screen position of whatever is straight
  // ahead of it.
  Mat3 view_matrix;
  int16_t center_x;
  int16_t center_y;
  // The vertices of the mesh being drawn, as its front end left them.
  union {
    ProjectedVertex projected[kRendererMaxVertices];
    ViewVertexScratch view;
  } vtx;
  // The screen vertices of the face being drawn.
  PlanarPoint polygon[kRendererMaxPolygonVertices];
} Renderer;

// How drawing a mesh ended. The game ignores it, and after a real divide
// fault the value returned means nothing (doc/game/divide-unwind.md).
enum RendererStatus {
  kRendererOk = 0,
  kRendererMalformed,      // the face stream has an unknown opcode
  kRendererProjectionTrap  // a test found that a divide would fault
};

// The three ways to draw an Entity's model, with as much detail as its
// depth calls for. The cull must have put its place in Entity.view.
//
//   RendererRenderMesh                a model that never turns, such as a
//                                     building, a cloud or a cannon round
//   RendererRenderOrientedMesh        a model turned by the Entity's
//                                     orientation, such as an aircraft
//   RendererRenderOrientedPlanarMesh  the same, flattened to the Entity's
//                                     own y in the view: the shadow of the
//                                     player's aircraft
//
// If a projection divide overflows, the rest of the mesh is not drawn and the
// call returns normally. For that each entry point calls setjmp first, and
// Idiv32x16 (m_math.h) comes back to it with longjmp.
enum RendererStatus RendererRenderMesh(const Entity *entity);
enum RendererStatus RendererRenderOrientedMesh(const Entity *entity);
enum RendererStatus RendererRenderOrientedPlanarMesh(const Entity *entity);

// The number of the first of the scratch Entities that stand for the
// explosions of a frame.
enum {
  kSceneRenderFirstExplosionEntity = 58
};

// The result of the cull, and the clouds' drift.
typedef struct SceneRenderState {
  // The pass tree: the Entities in view, a binary tree sorted by depth. An
  // Entity's first_child leads to those farther away than it is, and its
  // next_sibling to those as far or nearer.
  EntityPtr pass_head;
  // The Entities that are near but out of view, as a list through
  // next_sibling. The Backwinder looks for its target among them, because
  // what is behind the aircraft is here.
  EntityPtr fail_head;
  // Diagnostic counts, kept only with RETAL_FRAME_COUNTERS (retal.h).
  uint16_t visited_count;   // Entities examined
  uint16_t visible_count;   // of those, in view
  uint16_t culled_count;    // and out of view
  uint16_t rendered_count;  // Entities drawn
  // Explosions added to this frame.
  uint8_t explosion_count;
  // The wind moves all clouds alike, so one drift serves them all: a cloud
  // is drawn at its stored position less the drift. The rates are in 1/256
  // unit a tick, and the drift is a 16.16 value that every cull moves on by
  // the rate times the frame's length. A flight sets the rates at its start,
  // and SceneRenderInitialize leaves all four alone.
  uint16_t cloud_drift_x_rate;
  uint16_t cloud_drift_z_rate;
  uint32_t cloud_drift_x;
  uint32_t cloud_drift_z;
} SceneRenderState;

// The form a model is drawn in, from its depth.
enum GeometryLodKind {
  kGeometryLodCulled = 0,  // not drawn: wholly behind the camera
  kGeometryLodDot1,        // one pixel
  kGeometryLodDot2,        // 2 x 2 pixels
  kGeometryLodFar,         // a mesh, through the far front end
  kGeometryLodNear         // a mesh, through the near front end
};

typedef struct GeometryLodSelection {
  enum GeometryLodKind kind;
  uint8_t pixel;  // the colour of a dot
  // The rest is for a mesh. The offsets are in the geometry.
  uint8_t vertex_count_minus_one;
  uint16_t vertex_offset;
  uint16_t face_stream_offset;
} GeometryLodSelection;

// Chooses how to draw the model at `model_offset` in the geometry for an
// Entity at depth `view_depth` (Entity.view.z).
//
// A model has a threshold for each of its forms, the depth beyond which it
// is used. At full detail half of `view_depth` is compared with them, so
// every form lasts out to twice the distance it has at the two lower
// settings, where the whole depth is compared (g_lod_depth_halve). One step
// of a threshold is then 4 units (16 feet), against 2 units (8 feet).
//
// The last threshold works differently. Both sides of it have the most
// detailed mesh, and it chooses the front end: the near one up to it, the
// far one beyond. It is also the model's radius in units, which the cull
// uses to decide what is in view and to sort by depth.
void GeometrySelectLod(uint16_t model_offset, int16_t view_depth,
                       GeometryLodSelection *selection);

// Empties the pass tree and the list of what is out of view.
void SceneRenderInitialize(void);

extern SceneRenderState g_scene_render;

// The level of detail, which lasts for the session. The D key steps through
// three settings and sets both values (a_fly.c KeyCycleDetailLevel).
//
// The first is the high byte of the distance within which the cull looks at
// objects at all: 40, 30 or 20, which is 10240, 7680 or 5120 units
// (7.8, 5.8 or 3.9 miles). The player's altitude is added to it (r_frame.c).
//
// The second is 1 only at the highest setting. It halves the depth that
// chooses a model's form, so that models keep their detail out to twice the
// distance. The halved depth also chooses the front end and takes part in
// the test for a model behind the camera (GeometrySelectLod), so a change
// of scale is felt there too.
extern uint8_t g_scene_cull_range_hi;
extern uint8_t g_lod_depth_halve;

#endif  // RETAL_R_RENDER3D_H
