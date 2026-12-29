#!/usr/bin/env python3
"""Run the headless game through fixed scenarios and check what it reports.

Two kinds of check, kept apart on purpose:

  * equivalence: the profile switches print the simulation's state after a
    scripted flight. The expected lines are the values retal-c's DOS profile
    image prints for the same switches. They agree only if arithmetic, call
    order and the random stream agree.
  * characterization: SHA-256 of screenshots at fixed virtual times, and of
    each scenario's whole sound output (--wav). These come from this port
    itself, so they prove nothing about fidelity; they catch a refactor that
    changes a pixel or a sample. Regenerate with --update after a change
    that is meant to alter output.

  tools/regress.py BUILD/retal-headless GAME_DIR [--update]

GAME_DIR needs only RETAL.00 and RETAL.01, of the release whose hashes are in
README.md. A pilot log there is not used: the first
run makes one, by enrolling a pilot and leaving the game, and every scenario
starts from a copy of it.
"""

import concurrent.futures
import hashlib
import os
import shutil
import subprocess
import sys
import tempfile

GAME_FILES = ('RETAL.00', 'RETAL.01')
HERE = os.path.dirname(os.path.abspath(__file__))
EXPECTED = os.path.join(HERE, '..', 'tests', 'characterization.txt')

EQUIVALENCE = [
    (['/1'], 'retal-c flight complete: 1 frame(s), 20 rendered, 0 render IRQs'),
    (['/C'], 'retal-c flight complete: 1 frame(s), 21 rendered, 0 render IRQs'),
    (['/P:300'], 'retal-c flight profile: 300 frames, 33 rendered, '
                 'hdg 0750 roll 0700 pitch 07e0 pos -8354,-2635,4136'),
]

# From the first page to the main menu with a new pilot, ZZZ, then the Pacific
# for a war theatre, and out again, which writes the pilot log.
ENROLL = ('1000:1,1500:a,2000:enter,5000:esc,8000:z,8500:z,9000:z,12000:enter,'
          '15000:y,19000:2,23000:2,27000:esc,30000:enter,33000:y')

# The menus from the new pilot to the scramble mission's runway,
# which the flight reaches near 34 s.
MENUS_TO_SCRAMBLE = ('1000:1,1500:a,2000:enter,5000:enter,12000:7,'
                     '16000:enter,19000:1,23000:1,28000:6')

# name, arguments, screenshot times in milliseconds, and optionally how the
# run ends: by default it is stopped 100 ms after the last screenshot; a
# scenario that ends the game itself gives a later `quit` time as a limit
# and the `exits_with` text the game prints when it does, which is checked.
#
# Every run starts from fresh copies of the game files and the new pilot log,
# so no scenario depends on what another one saved.
SCENARIOS = [
    ('title', ['/T'], [1500, 4000, 12000]),
    # Nose down and left until the ground, which ends the flight near 6 s.
    ('zulu', ['/Z', '--hold=3000:up:800', '--hold=5000:left:600'],
     [2000, 4500, 5500]),
    # A climb, then cannon bursts and alternating chaff and flare releases
    # with the threat lamp lit: the guidance, decoy and pool paths.
    ('combat', ['/Z', '--hold=1000:down:400', '--keys=' + ','.join(
        ['%d:space' % t for t in range(4000, 30000, 1500)] +
        ['%d:c,%d:v' % (t, t + 700) for t in range(5000, 30000, 3000)])],
     [10000, 20000, 30000]),
    ('menus', ['/S', '--keys=1000:1,1500:a,2000:enter,5000:enter,12000:7,'
               '16000:enter,19000:1,23000:1,28000:6'], [9000, 20000, 26000,
                                                         34000]),
    # The same way through the menus and on into the flight, where the sound
    # driver is loaded (a /Z flight has none): engine and weapon-select
    # cues, cannon fire on the runway.
    ('sortie', ['/S', '--keys=1000:1,1500:a,2000:enter,5000:enter,12000:7,'
                '16000:enter,19000:1,23000:1,28000:6,36000:enter,'
                '42000:enter,48000:enter,54000:space,56000:space'],
     [40000, 46000, 52000, 58000]),
    # The scramble sortie again, on the runway: every camera (F1..F12), the
    # three MFDs, radar range, stealth, the weapon cycle, a target lock,
    # cannon and missile fire, chaff and flare.
    ('views', ['/S', '--keys=' + MENUS_TO_SCRAMBLE + ',' + ','.join(
        ['%d:%s' % (t, k) for t, k in [
            (46000, 'f5'), (48000, 'f6'), (50000, 'f7'), (52000, 'f8'),
            (54000, 'f9'), (56000, 'x58'), (58000, 'f2'), (60000, 'f3'),
            (62000, 'f4'), (64000, 'x57'), (66000, 'f10'), (68000, 'f1'),
            (70000, '1'), (71000, '2'), (72000, '3'), (73000, 'r'),
            (74000, 'r'), (75000, 's'), (76000, 'enter'), (77000, 't'),
            (78000, 'space'), (80000, 'enter'), (81000, 'space'),
            (83000, 'c'), (84000, 'v'), (85000, 's')]])],
     [47000, 49000, 51000, 53000, 55000, 57000, 59000, 61000, 63000, 65000,
      67000, 72500, 74500, 79000, 82000, 86000]),
    # Mission 2 (Firebolt) from the runway: brakes off and supercruise run
    # the aircraft into trouble on the ground, and the debrief follows. Then
    # the mission-control pages, and the main menu's: top guns, plane,
    # armament, war theatre, and head to head, whose comm port (F2) reports
    # the missing UART.
    ('campaign', ['/S', '--keys=1000:1,1500:a,2000:enter,5000:enter,'
                  '12000:7,16000:enter,19000:1,23000:2,28000:6,44000:b,'
                  '45000:z,52000:enter,56000:3,62000:enter,66000:2,72000:enter,76000:4,'
                  '82000:enter,86000:5,90000:5,96000:enter,100000:3,'
                  '106000:2,110000:4,116000:enter,120000:2,126000:2,'
                  '130000:8,136000:f2,142000:f7'],
     [46000, 60000, 70000, 80000, 88000, 94000, 104000, 114000, 124000,
      134000, 140000, 146000]),
    # Zulu Alert from the main menu: its briefing page, a flight with every
    # MFD page cycled through, the crash's debrief, and the main menu's
    # save-and-exit prompt, answered yes, which ends the process: the
    # game's own way out, checked by what it prints.
    ('mainmenu', ['/S', '--keys=1000:1,1500:a,2000:enter,5000:enter,'
                  '12000:6,24000:1,25000:1,26000:1,27000:2,28000:2,29000:2,'
                  '30000:3,31000:3,32000:3,34000:esc,35000:esc,40000:esc,'
                  '48000:esc,52000:y'],
     [14000, 22000, 24500, 25500, 26500, 27500, 28500, 29500, 30500, 31500,
      32500, 38000, 50000],
     {'quit': 70000, 'exits_with': 'retal-c platform ready'}),
    # The EGA card (/E): its palette through the attribute controller. Only
    # the title and menus: like retal-c (D018), the flight is VGA only, and
    # /E /Z fails with status 10.
    ('ega-title', ['/E', '/T'], [1500, 4000, 12000]),
]


def run(binary, directory, arguments):
    # Returns what the game printed, and what went wrong or "". A sanitizer
    # reports to stderr, and some of its reports leave the exit status at 0.
    result = subprocess.run([binary, directory] + arguments, cwd=directory,
                            capture_output=True, text=True, timeout=600)
    problem = ''
    if result.returncode != 0:
        problem = 'exit status %d' % result.returncode
    if result.returncode != 0 or 'runtime error' in result.stderr or \
            'Sanitizer' in result.stderr:
        problem = (problem + '\n' + result.stderr).strip()
    return result.stdout.strip(), problem


def find_game_files(game):
    # The paths of the two game files, whatever the case of their names.
    names = {name.upper(): name for name in os.listdir(game)}
    for wanted in GAME_FILES:
        if wanted not in names:
            sys.exit('%s has no %s' % (game, wanted))
    return [os.path.join(game, names[wanted]) for wanted in GAME_FILES]


def fresh_copy(files, root, name):
    # A directory of its own for one run, with copies of these files.
    directory = os.path.join(root, name)
    os.mkdir(directory)
    for path in files:
        shutil.copy(path, os.path.join(directory,
                                       os.path.basename(path).upper()))
    return directory


def make_pilot_log(binary, files, root):
    # Returns the path of a pilot log with one new pilot.
    work = fresh_copy(files, root, 'enroll')
    output, problem = run(binary, work,
                          ['/S', '--keys=' + ENROLL, '--quit=45000'])
    path = os.path.join(work, 'RETAL.LOG')
    if problem or not os.path.exists(path):
        sys.exit('no pilot log was written: %s' % (problem or output or
                                                   'no output'))
    return path


def play(binary, files, root, scenario):
    # Runs one scenario. Returns what it printed, what went wrong or "", and a
    # line with the hash of each of its pictures and of its sound.
    name, arguments, times = scenario[:3]
    ending = scenario[3] if len(scenario) > 3 else {}
    work = fresh_copy(files, root, name)
    shots = ['--shot=%d:%s-%d.ppm' % (t, name, t) for t in times]
    quit_at = '--quit=%d' % ending.get('quit', max(times) + 100)
    output, problem = run(binary, work, arguments + shots +
                          ['--wav=%s.wav' % name, quit_at])
    lines = []
    for key, file_name in [('%s-%d' % (name, t), '%s-%d.ppm' % (name, t))
                           for t in times] + [('%s-sound' % name,
                                               '%s.wav' % name)]:
        path = os.path.join(work, file_name)
        digest = 'missing'
        if os.path.exists(path):
            with open(path, 'rb') as handle:
                digest = hashlib.sha256(handle.read()).hexdigest()
        lines.append('%s %s' % (key, digest))
    return output, problem, lines


def main(argv):
    if len(argv) < 2:
        sys.exit(__doc__)
    binary, game = os.path.abspath(argv[0]), os.path.abspath(argv[1])
    files = find_game_files(game)
    update = '--update' in argv
    failures = 0
    root = tempfile.mkdtemp(prefix='retal-regress-')
    try:
        for index, (arguments, expected) in enumerate(EQUIVALENCE):
            work = fresh_copy(files, root, 'equivalence%d' % index)
            output, problem = run(binary, work, arguments)
            ok = expected in output and not problem
            failures += not ok
            print('%-4s equivalence %s: %s' % ('ok' if ok else 'FAIL',
                                               ' '.join(arguments),
                                               problem or output))
        files.append(make_pilot_log(binary, files, root))
        lines = []
        with concurrent.futures.ThreadPoolExecutor(os.cpu_count()) as pool:
            results = pool.map(
                lambda scenario: play(binary, files, root, scenario), SCENARIOS)
            for scenario, (output, problem, new_lines) in zip(SCENARIOS,
                                                              results):
                ending = scenario[3] if len(scenario) > 3 else {}
                if problem:
                    failures += 1
                    print('FAIL run %s: %s' % (scenario[0], problem))
                if 'exits_with' in ending:
                    ok = ending['exits_with'] in output
                    failures += not ok
                    print('%-4s exit %s: %s' % ('ok' if ok else 'FAIL',
                                                scenario[0],
                                                output or 'no output'))
                lines += new_lines
        if update:
            with open(EXPECTED, 'w') as handle:
                handle.write('\n'.join(lines) + '\n')
            print('updated', os.path.relpath(EXPECTED))
        else:
            known = dict(line.split() for line in open(EXPECTED)
                         if line.strip()) if os.path.exists(EXPECTED) else {}
            for line in lines:
                key, digest = line.split()
                ok = digest != 'missing' and known.get(key) == digest
                failures += not ok
                print('%-4s characterization %s' % ('ok' if ok else 'FAIL', key))
    finally:
        shutil.rmtree(root)
    return 1 if failures else 0


if __name__ == '__main__':
    sys.exit(main(sys.argv[1:]))
