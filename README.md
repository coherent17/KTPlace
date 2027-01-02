<h1 align="center">KTPlace</h1>

<p align="center">
  <b>An open-source know thyself placement engine.</b><br>
  Global placement, legalization and detailed placement in modern C++,<br>
  from the command line, a Tcl shell or a desktop window.
</p>

<p align="center">
  <a href="https://github.com/coherent17/KTPlace/actions/workflows/ci.yml"><img src="https://github.com/coherent17/KTPlace/actions/workflows/ci.yml/badge.svg" alt="CI"></a>
  <a href="https://github.com/coherent17/KTPlace/releases"><img src="https://img.shields.io/github/v/release/coherent17/KTPlace" alt="Release"></a>
  <a href="LICENSE"><img src="https://img.shields.io/badge/license-MIT-blue.svg" alt="MIT license"></a>
  <img src="https://img.shields.io/badge/C%2B%2B-23-00599C.svg" alt="C++23">
  <img src="https://img.shields.io/badge/platform-Linux%20%7C%20Windows-lightgrey.svg" alt="Linux and Windows">
</p>

<p align="center">
  <a href="#quick-start">Quick start</a> ·
  <a href="#results">Results</a> ·
  <a href="#command-line">Command line</a> ·
  <a href="#tcl">Tcl</a> ·
  <a href="#window">Window</a> ·
  <a href="#options">Options</a> ·
  <a href="#algorithms">Algorithms</a> ·
  <a href="docs/README.md">Guides</a>
</p>

<p align="center">
  <img src="assets/adaptec1.gif" width="49%" alt="adaptec1 from global placement to the final placement">
  <img src="assets/adaptec1_routing_demand.gif" width="49%" alt="Routing demand during the same run">
</p>

<p align="center"><sub>adaptec1 (211,447 cells) with the default flow, and the routing demand of the same run.</sub></p>

KTPlace reads a chip design, finds a place for every cell so that the wires are short, and writes the
placement. KT stands for *know thyself*: nothing in it is a black box.

- **Explained.** Every algorithm is written from its paper, in readable C++, and the
  [guides](docs/README.md) explain each one from basic calculus up.
- **Visible.** Watch a run in the window, or afterwards as a GIF.
- **Reproducible.** The same input gives a byte-identical placement with any number of threads, on Linux
  and on Windows.
- **Complete.** Movable macros, cells of several rows, fence regions, Bookshelf and LEF/DEF input, and a
  legality check that is independent of the placers.

## Quick start

With g++ 13 or newer and GNU make (nothing else has to be installed), on Linux or in the UCRT64 shell of
[MSYS2](https://www.msys2.org) on Windows (`pacman -S make mingw-w64-ucrt-x86_64-gcc`):

```sh
git clone --recurse-submodules https://github.com/coherent17/KTPlace.git
cd KTPlace
make -j"$(nproc)"            # add GUI=1 for the window
source ktplace.sh            # puts ktplace on the PATH
ktplace benchmark/bookshelf/ICCAD04/ibm01 -w output/ibm01
```

`output/ibm01` then holds `placed.pl`, the pictures in `plots/`, the logs and the time of every step.
Ready-made programs are under [Releases](#releases).

## Results

Wirelength (HPWL, in millions) of the default flow on the ISPD 2005 contest designs, next to published
results. Lower is better. Every KTPlace result passes the contest's own evaluator.

| design | KTPlace | RePlAce | DREAMPlace + ABCDPlace | ePlace | POLAR | SimPL |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| adaptec1 | **71.92** | 73.01 | 73.21 | 74.63 | 77.21 | 77.42 |
| adaptec2 | **80.68** | 81.45 | 82.03 | 84.84 | 86.16 | 91.01 |
| adaptec3 | **188.09** | 190.45 | 193.21 | 194.57 | 201.30 | 203.84 |
| adaptec4 | **170.73** | 172.22 | 174.41 | 179.02 | 182.37 | 184.70 |
| bigblue1 | 89.08 | **89.05** | 89.45 | 90.99 | 94.67 | 94.66 |
| bigblue2 | **134.26** | 136.67 | 136.92 | 141.83 | 143.85 | 145.87 |
| bigblue3 | **296.55** | 298.61 | 304.17 | 308.77 | 324.53 | 351.55 |
| bigblue4 | **735.83** | 740.57 | 744.42 | 753.20 | 781.06 | 790.28 |
| geometric mean | 1.00× | 1.010× | 1.018× | 1.039× | 1.071× | 1.097× |

Sources: RePlAce (Cheng et al., IEEE TCAD 2019), DREAMPlace with ABCDPlace (Lin et al., IEEE TCAD 2020),
ePlace and POLAR (Lu et al., ACM TODAES 2015, Table II), SimPL (Kim, Lee, Markov, CACM 2013, Table 1).

On the ICCAD04 designs, which have movable macros, the wirelength is on average 12% below Kraftwerk2's
published results and 11% below NTUplace3's. [`benchmark/bm_status.md`](benchmark/bm_status.md) lists
every design, the fenced ISPD 2015 ones included; [`benchmark/README.md`](benchmark/README.md) says where
the designs come from.

## Command line

```sh
ktplace <input_dir> [options]
```

| option | meaning |
| --- | --- |
| `-w, --work-dir <dir>` | where everything is written (default: the current directory) |
| `-tcl, --tcl <file>` | a Tcl script that sets options, or is the run itself |
| `-j, --threads <n>` | how many threads to use (default: all the machine has) |
| `--shell` | interactive Tcl shell |
| `--gui` | the window (needs `make GUI=1`) |
| `-v, --verbose` | show the trace log too |

A directory with a `.def` file is read as LEF/DEF, any other as Bookshelf; gzipped files are read directly.
Messages go to stderr and the log files, never to stdout.

### Where the time goes

Every run writes the time of each step into `ktplace_timer.json`, and the profiler shows it:

```sh
scripts/profile_report.py output/ibm01                  # prints the steps, writes output/ibm01/profile.html
scripts/profile_report.py output/ibm01 output/before    # the same next to an earlier run
```

`profile.html` opens in any browser. It draws the run over time, each step in a shade that says how many
threads it kept busy; click a step to look inside it.

## Tcl

Every step is a command, so a script can be the whole run:

```tcl
# ktplace -w output/ibm01 -tcl flow.tcl
add_option eplace overflow 0.1
read_design benchmark/bookshelf/ICCAD04/ibm01
gplace_design                  ;# or: gplace_design simpl
legalize_placement
detail_place
check_placement
write_placement                ;# output/ibm01/placed.pl
```

| command | does |
| --- | --- |
| `read_design <dir>` | load a design |
| `gplace_design [eplace\|simpl\|ntuplace1\|kraftwerk2]` | global placement |
| `legalize_placement [abacus\|tetris\|ripplelg]` | legalization |
| `detail_place [fastdp\|abcdplace]` | detailed placement |
| `place_design` | all three |
| `write_placement [file]`, `write_plots` | write the placement; draw the pictures |
| `report_hpwl`, `report_design`, `check_placement` | wirelength; size; legality (1 if legal) |
| `get_cells <pattern> ...`, `get_cells -of_objects <nets>` | cells by name, or on nets |
| `get_nets <pattern> ...`, `get_nets -of_objects <cells>` | nets by name, or of cells |
| `create_fence <name> {x1 y1 x2 y2} ...`, `add_cells_to_fence <name> <cells>` | see below |
| `add_option`, `report_options` | see [Options](#options) |

A script with only `add_option` lines runs the default flow with those options. The same commands work in
`ktplace --shell` and in the window's console, where `help` lists all of them and the supported Tcl.

A fence is an area for certain cells: they are placed inside it and all others outside.

```tcl
read_design benchmark/bookshelf/ICCAD04/ibm01
create_fence corner {0 0 600 900} {600 0 900 400}      ;# an L of two boxes
add_cells_to_fence corner a1? a20*                     ;# ? is one character, * any number of them
add_cells_to_fence corner [get_cells -of_objects [get_nets net1?]]
place_design
```

Square brackets are ordinary characters in a pattern; put a name that has them in braces: `{data[3]*}`.

## Window

<p align="center">
  <img src="assets/gui_demo.gif" width="100%" alt="The KTPlace window placing adaptec1">
</p>

```sh
make GUI=1 && build/bin/ktplace --gui [<input_dir>]
```

Press Run, or go stage by stage, and watch the cells move. All 2.2 million cells and nets of `bigblue4`
are drawn, without a graphics card.

- Click a stage, or a point of the wirelength chart, to go back to it. Space replays the run.
- Click a cell for its size, place and nets. Ctrl+E draws what it connects to; N draws every net.
- D goes through the heat maps: cell density, pin density, routing demand.
- Ctrl+, opens a form with every option; Copy as Tcl turns it into a script.
- Ctrl+F finds cells and nets by name, **Ctrl+K** finds every command, and **F1** lists the keys.

The console also has `layout_*` commands that select cells, move the view and save pictures
(`help layout_select`).

## Options

```tcl
add_option global_placer algorithm simpl
add_option visualizer plot 0
```

`echo report_options | ktplace --shell` lists every option with its value, default and meaning. The most
useful ones:

| component | key | effect (default) |
| --- | --- | --- |
| `global_placer` | `algorithm` | `eplace`, `simpl`, `ntuplace1`, `kraftwerk2` (`eplace`) |
| `global_placer` | `macros_first` | give movable macros (cells of more than 3 rows) their legal places first, then place the other cells again around them (`1`) |
| `legalizer` | `algorithm` | `abacus`, `tetris`, `ripplelg` (`abacus`) |
| `detailed_placer` | `algorithm` | `fastdp`, `abcdplace` (`fastdp`) |
| `cluster` | `algorithm` | `louvain` or `leiden` places clusters of connected cells first (`none`) |
| `eplace` | `overflow` | stop when this share of the cell area is in overfull bins; less is slower (`0.07`) |
| `eplace` | `density` | how full a bin may be (`0.97`) |
| `eplace` | `growth` | how fast the spreading force grows; closer to `1` is slower and a little better (`1.015`) |
| `fastdp` | `loss_passes` | passes in which a swap may lose wirelength; more are slower and a little better (`20`) |
| `flow` | `threads` | how many threads to use from the next step on, unless `-j` says it; `0` is all the machine has (`0`) |
| `visualizer` | `plot` | `0` draws no pictures, which saves time on large designs (`1`) |
| `visualizer` | `anim_max_frames` | most frames in a GIF (`360`) |

## Algorithms

| stage | algorithm | follows | guide |
| --- | --- | --- | --- |
| Global placement | ePlace (default) | Lu et al., ACM TODAES 2015 | [ePlace](docs/global-placement/eplace/README.md) |
| | SimPL | Kim, Lee, Markov, IEEE TCAD 2012 | [SimPL](docs/global-placement/simpl/README.md) |
| | Kraftwerk2 | Spindler, Schlichtmann, Johannes, IEEE TCAD 2008 | [Kraftwerk2](docs/global-placement/kraftwerk2/README.md) |
| | NTUplace | Chen, Hsu, Jiang, Chang, ISPD 2005 | |
| | clusters first, for ePlace and SimPL | Louvain: Blondel et al., J. Stat. Mech. 2008; Leiden: Traag, Waltman, van Eck, Sci. Rep. 2019 | |
| Legalization | Abacus (default) | Spindler, Schlichtmann, Johannes, ISPD 2008 | [Abacus](docs/legalization/abacus/README.md) |
| | Tetris | Hill, US patent 6,370,673, 2002 | |
| | RippleLG, for mixed cell heights | Li et al., DAC 2018 | |
| | least movement, for macros | Cong, Xie, ASP-DAC 2006 | |
| Detailed placement | FastDP (default) | Pan, Viswanathan, Chu, ICCAD 2005 | [FastDP](docs/detailed-placement/fastdp/README.md) |
| | ABCDPlace, faster but improves less | Lin et al., IEEE TCAD 2020 | |

Movable macros are placed together with all other cells, then moved apart as little as possible; all global
placers but Kraftwerk2 then place the other cells again around them.

## Releases

Each [release](https://github.com/coherent17/KTPlace/releases) has these programs for x86-64, each with
ibm01 to try it on:

| file | runs on | has the window |
| --- | --- | --- |
| `…-windows-x86_64.zip` | Windows 10 or newer | yes; a double click on `ktplace.exe` opens it |
| `….AppImage` | Ubuntu 24.04, Debian 13, Fedora 39 or newer | yes; opens it when started without arguments |
| `…-linux-x86_64.tar.gz` | the same | yes, with `ktplace --gui` |
| `…-linux-x86_64-static.tar.gz` | any Linux | no |

Unpack a tarball and `source` its `ktplace.sh`. Make the AppImage executable and start it; on a system
without FUSE, set `APPIMAGE_EXTRACT_AND_RUN=1`. `make release` builds the files for the system it runs on.

## Contributing

```sh
make test       # unit tests; needs libboost-test-dev
make format     # needs clang-format
make hooks      # checks both before every commit
make docs       # the guides at http://127.0.0.1:8000/KTPlace/
```

Work on a branch and open a pull request; CI must pass. A change that should not move results must leave
`placed.pl` byte-identical; one that does says by how much in
[`benchmark/bm_status.md`](benchmark/bm_status.md). The code conventions and a tour of the source are in
[CLAUDE.md](CLAUDE.md).

## License

[MIT](LICENSE). The window's fonts in `src/gui/fonts/` have their own licences.
