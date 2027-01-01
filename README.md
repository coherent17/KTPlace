<h1 align="center">KTPlace</h1>

<p align="center">
  <b>An open-source know thyself placement engine.</b><br>
  ePlace global placement, Abacus legalization and FastDP detailed placement in modern C++,<br>
  driven from the command line, a Tcl shell or a desktop GUI.
</p>

<p align="center">
  <a href="https://github.com/coherent17/KTPlace/actions/workflows/ci.yml"><img src="https://github.com/coherent17/KTPlace/actions/workflows/ci.yml/badge.svg" alt="CI"></a>
  <a href="https://github.com/coherent17/KTPlace/releases"><img src="https://img.shields.io/github/v/release/coherent17/KTPlace" alt="Release"></a>
  <a href="LICENSE"><img src="https://img.shields.io/badge/license-MIT-blue.svg" alt="MIT license"></a>
  <img src="https://img.shields.io/badge/C%2B%2B-23-00599C.svg" alt="C++23">
  <img src="https://img.shields.io/badge/platform-Linux-lightgrey.svg" alt="Linux">
</p>

<p align="center">
  <a href="#why-know-thyself">Why "know thyself"</a> ·
  <a href="#quick-start">Quick start</a> ·
  <a href="#tcl-flows-and-the-console">Tcl flows</a> ·
  <a href="#desktop-gui">GUI</a> ·
  <a href="#configuration">Configuration</a> ·
  <a href="#benchmarks">Benchmarks</a> ·
  <a href="#install-a-release">Install a release</a> ·
  <a href="docs/README.md">Documentation</a>
</p>

<p align="center">
  <img src="assets/adaptec1.gif" width="49%" alt="ePlace global placement, legalization and detailed placement of adaptec1">
  <img src="assets/adaptec1_routing_demand.gif" width="49%" alt="Routing demand of the same adaptec1 run, frame by frame">
</p>

<p align="center"><sub>
adaptec1 (ISPD 2005) with the default flow. Right: the same run's routing
demand, frame for frame; each net spreads one unit over its pins' bounding box (1/(w·h) per unit area).
Drawn with <code>anim_zoom 1</code> and <code>anim_max_frames 160</code>.
</sub></p>

<p align="center">
  <img src="assets/gui_demo.gif" width="100%" alt="Using the KTPlace GUI on adaptec1: opening the design, global placement with every net drawn, legalization and detailed placement, the nets of one cell, the routing demand, the Tcl console and the replay">
</p>

<p align="center"><sub>
The desktop GUI on adaptec1 (211,447 cells, 221,142 nets): open the design, place it stage by stage,
draw every net or only those of one cell, map the routing demand, and replay the run.
</sub></p>

## Why "know thyself"

The KT in KTPlace stands for *know thyself*, and it is the project's goal: a placer
with no black boxes. Whoever uses or works on KTPlace should be able to know
everything it does, and why.

- **Every algorithm is built from its paper.** Each stage is implemented here, in
  readable modern C++, from the publication it follows, and the
  [references](docs/references.md) list them all.
- **Every algorithm is explained from first principles.** The
  [documentation](docs/README.md) walks through each one, from the basic math up to
  the paper's last section, and assumes only basic calculus. The shared background
  (the placement problem, the linear algebra, solving large systems, net models) is
  written once in [Foundations](docs/foundations/README.md), and there are guides to
  [ePlace](docs/global-placement/eplace/README.md),
  [SimPL](docs/global-placement/simpl/README.md),
  [Kraftwerk2](docs/global-placement/kraftwerk2/README.md),
  [Abacus](docs/legalization/abacus/README.md) and
  [FastDP](docs/detailed-placement/fastdp/README.md).
- **Every run can be watched.** Animations, convergence plots, routing-demand maps and
  the GUI show what each stage does to the placement, step by step.
- **Every result is reproducible.** The same input gives a byte-identical placement on
  every run.

## Highlights

- **A complete flow.** ePlace, SimPL, Kraftwerk2 or NTUplace for global placement; Abacus, Tetris or RippleLG for
  legalization; FastDP for detailed placement; and an independent legality check (overlaps, die, rows, sites, fences).
- **Macros, multi-row cells and fences.** Movable macros are placed together with the small cells, moved apart as
  little as possible, and the small cells are placed again around them; cells taller than a row and the fence
  regions of ISPD 2015 are supported.
- **Bookshelf and LEF/DEF.** The format is detected from the directory; gzipped files are read directly.
- **Scriptable.** Every step is a Tcl command: run a script, type into `ktplace --shell`, or use the GUI's console.
- **Deterministic.** The same input gives a byte-identical placement with any number of threads, and CI
  compares two runs on every change.
- **Pictures built in.** An animated GIF of the run, a routing-demand GIF in step with it and a
  high-resolution final image, all rendered in C++ with no external tools.
- **Explained from first principles.** A step-by-step guide to each algorithm in [`docs/`](docs/README.md).
- **Self-contained.** oneTBB, zlib and CImg are submodules linked into the binary; a release runs on any x86-64 Linux.

## Quick start

```sh
git clone --recurse-submodules https://github.com/coherent17/KTPlace.git
cd KTPlace
make -j"$(nproc)"
source ktplace.sh
ktplace benchmark/bookshelf/ICCAD04/ibm01 -w output/ibm01
```

`output/ibm01` then holds `placed.pl`, `plots/placement.gif`, `plots/routing_demand.gif`, the final
`plots/placement.png` and the logs.

## Usage

```sh
ktplace <input_dir> [options]
ktplace benchmark/bookshelf/ICCAD04/ibm01 -w output/ibm01
```

A directory with a `.def`/`.def.gz` is read as LEF/DEF, anything else as Bookshelf.

| option | meaning |
| --- | --- |
| `-w, --work-dir <dir>` | where everything is written (default: cwd) |
| `-tcl, --tcl <file>` | Tcl script that configures the run, or is the run (below) |
| `--shell` | interactive Tcl console (prompt on stderr) |
| `--gui` | the desktop window (needs `make GUI=1`) |
| `-v, --verbose` | also echo the trace log to the console |

Everything a run writes goes under `-w`: `placed.pl`, `plots/` (`placement.gif`, the matching
`routing_demand.gif`, the final `placement.png` and, with SimPL, `simpl_convergence.png`), `ktplace.log`
and `ktplace_trace.log`. stdout is never written.

## Tcl flows and the console

The flow is also a set of Tcl commands, so a script can be the run itself:

```tcl
# flow.tcl:  ktplace -w output/ibm01 -tcl flow.tcl
add_option eplace overflow 0.1
read_design benchmark/bookshelf/ICCAD04/ibm01
gplace_design                  ;# or: gplace_design simpl
puts "after global placement: [report_hpwl]"
legalize_placement
detail_place
check_placement
write_placement                ;# <work-dir>/placed.pl, or write_placement <file>
```

| command | does |
| --- | --- |
| `read_design [dir]` | load a Bookshelf or LEF/DEF design (default: the opened or given design) |
| `gplace_design [eplace\|simpl\|ntuplace1\|kraftwerk2]` | global placement (default: `flow algorithm`) |
| `legalize_placement [abacus\|tetris\|ripplelg]` | legalization (default: `flow legalizer`) |
| `detail_place` | FastDP |
| `place_design` | the three above, in order |
| `write_placement [file]` | write the `.pl` |
| `write_plots` | draw the GIFs and the final image now (otherwise at the end) |
| `report_hpwl` | log the HPWL and return it |
| `report_design`, `check_placement` | the design report; the legality check (returns 1 if legal) |
| `help [command]`, `<command> -h` | list the ktplace commands, or show one command's usage |
| `ls`, `cd`, `pwd`, `exec <command>` | file system and shell commands; `exec` returns the output |

The language is a small Tcl subset: `set`, `unset`, `incr`, `expr`, `if`, `while`, `foreach`, `list`,
`lindex`, `llength`, `lappend`, `string`, `info`, `puts`, `error` and `source`. `help` lists every command.

A script with only `add_option` lines still configures the default flow, and a design directory on
the command line is read before the script runs. The same commands work in three places:

- **Script:** `ktplace -tcl flow.tcl`.
- **Shell:** `ktplace --shell [<dir>]`, with line editing (Left/Right, Home/End, Ctrl-A/E/U/K).
- **GUI:** the Tcl console tab next to the log (Ctrl+T). It works on the design in the window: open one
  and go on with `gplace_design`, or look around after a run.

`source <file>` works in all three, and the shell and the console share a history in
`~/.ktplace_history` (Up/Down recall earlier commands).

## Desktop GUI

`ktplace --gui` runs the same flow in a window: open a design, press Run or go stage by stage, and
watch the cells move while the log streams below.

- **Layout.** Every cell is drawn and, with N, every net, all 2.2 million of each for bigblue4. No
  graphics card is needed. Where cells are smaller than a pixel, the brightness shows how full the
  spot is, and orange marks cells on top of each other; where many nets cross, they glow.
- **Flow** panel: the wirelength and time of each stage, and a chart of the wirelength through the run.
  Click a stage or a point of the chart to go back to it; Space replays the run.
- **Design** and **Layers** panels: the design's size and utilisation; show, hide or recolour the rows,
  fences, fixed macros (hatched), movable macros (over 16 typical cells in area), standard cells, pads,
  short nets, long nets (their box spans over a tenth of the die) and the routing demand.
- **Selection** panel: click a cell to see its size, place, fence and nets; click a net to mark it,
  double-click it to zoom to it. Ctrl+click adds or removes cells, Ctrl+E draws the nets of the
  selected cells.
- **Locate** (Ctrl+F) finds cells or nets by name or pattern (`a12*`, `*clk*`, `n?7`), selects them and
  zooms to them.
- Drag moves the view, the wheel zooms at the cursor, Shift+drag zooms to a box, F fits the chip.
  **Ctrl+K** searches all commands, and F1 lists the keys. Drag the edge of a panel to resize it, or
  hide it with the buttons at the top right; the window remembers both.
- The **Tcl console** next to the log runs every command of the flow, and these for the view:

| command | does |
| --- | --- |
| `layout_select ?-add? pattern ...` | select the cells whose names match; returns how many |
| `layout_mark_nets pattern ...` | mark the nets whose names match; returns how many |
| `layout_connectivity ?on\|off?` | show or hide the nets of the selected cells; returns how many |
| `layout_clear` | drop the selected cells and the marked nets |
| `layout_view_all`, `layout_view_selection` | show the whole die; show the selection |
| `layout_view_area x1 y1 x2 y2` | show an area, in design units |
| `layout_layer ?layer? ?on\|off?` | list the layers, or show or hide one: `rows`, `fences`, `macros`, `cells`, `blocks` (movable macros), `pads`, `short_nets`, `long_nets`, `demand`, `selection` |
| `layout_capture file.png` | save the view as an image |

To try it without building anything, download the release's AppImage (see
[Install a release](#install-a-release)). From source, `make GUI=1` links the window in. That needs the
X11 headers; a plain `make` needs nothing of this, and its `--gui` says how to get the window.

```sh
sudo apt-get install libxcursor-dev libxi-dev libxinerama-dev libxrandr-dev   # Ubuntu, Debian
make GUI=1      # build/bin/ktplace, with --gui
make gui-test   # the GUI suite; it needs no display
ktplace --gui [<input_dir>] [-w <dir>] [-tcl <file>]   # given a design, it starts placing it
```

`scripts/gui_demo.sh` records the demo above: `scripts/gui_demo.cc` works the real window off screen
with mouse and key events, and ffmpeg encodes what it shows.

## Configuration

A Tcl script passed with `-tcl` sets options with `add_option <component> <key> <value>`; anything
not set keeps its default, and a misspelled key stops the run with the list of valid ones:

```tcl
add_option flow algorithm simpl       # eplace is the default
add_option simpl grid 64
add_option visualizer anim 0
```

On a large design, `add_option visualizer plot 0` saves all of the drawing time. Each component's
keys and defaults are in its `*_options.h`.

<details>
<summary><b>All option keys</b></summary>

| component | key | effect (default) |
| --- | --- | --- |
| `flow` | `algorithm` | global placer: `eplace`, `simpl`, `ntuplace1` or `kraftwerk2` (`eplace`) |
| `flow` | `legalizer` | `abacus`, `tetris` or `ripplelg` (`abacus`); before `abacus` or `tetris`, the cells taller than a row are placed, largest first, each at the nearest free place |
| `flow` | `macro_rows` | movable cells spanning more rows than this are macros: they are legalized right after global placement, and ePlace and SimPL place the other cells again around them (`3`) |
| `visualizer` | `plot` | draw anything at all: frames, GIF, final still; `0` draws nothing (`1`) |
| `visualizer` | `anim` | record frames and assemble the GIF (`1`) |
| `visualizer` | `anim_max_frames` | most frames a GIF may have; a longer run is thinned out evenly (`360`) |
| `visualizer` | `anim_zoom` | frame scale, vs 768x768 (`2`) |
| `visualizer` | `anim_blend` | GIF frames per placement step: the snapshot plus N-1 frames interpolated from the previous one; `1` turns blending off (`3`) |
| `visualizer` | `final_zoom` | final still scale, vs 768x768 (`8`) |
| `visualizer` | `svg_frames` | also write every snapshot as an SVG under `plots/frames/` (`0`) |
| `visualizer` | `congestion` | also write `routing_demand.gif`, in step with `placement.gif` (`1`) |
| `visualizer` | `congestion_bins` | routing-demand grid, bins across the die (`128`) |
| `eplace` | `overflow`, `density` | stop when this share of the cell area is still in overfull bins (`0.07`); how full a bin may be (`0.97`) |
| `eplace` | `growth`, `first_weight` | factor on the density weight per iteration: closer to `1` is slower and a little shorter (`1.015`); density force over wirelength force at the start (`0.01`) |
| `eplace` | `grid`, `iters`, `seed`, `trace_every`, `report_every` | density bins across the die, `0` picks them from the number of cells (`0`); iteration limit, random seed, and how often to record a frame (`10`) and a table row (`50`) |
| `simpl` | `trace_every` | frame every N global iterations; `0` turns them off (`2`) |
| `simpl` | `trace_series` | which placement those frames show: `lss` (the solver's, spreading out smoothly), `lal` (the look-ahead legalized one), or `both` (`lss`) |
| `simpl` | `report_every` | a row of the convergence table (lower and upper bound, gap, overflow) every N iterations; `0` turns it off (`5`) |
| `simpl` | `cg_every` | frame every N conjugate-gradient iterates of global placement; `0` turns them off (`0`) |
| `simpl` | `init_cg_every` | frame every N conjugate-gradient iterates of the first initial-placement solve; `0` turns them off (`4`) |
| `simpl` | `init_net` | initial placement net model: `star` (placement-independent star model), `b2b` (the paper's Bound2Bound), or `star_b2b`, the star model and then a few Bound2Bound rounds (`star_b2b`) |
| `simpl` | `grid` | bins across the die for look-ahead legalization; `0` picks about 5 cells per bin (`0`) |
| `simpl` | `cg_tol`, `init_iters`, `iters`, `seed`, `fences`, `density`, `alpha_base` | solver settings |
| `ntuplace1` | `leaf_cells`, `max_levels`, `retries`, `verbose` | partitioner settings |
| `kraftwerk2` | `movement` | target movement per iteration in average cell sizes, the paper's quality/runtime knob (`8`) |
| `kraftwerk2` | `overlap`, `density`, `large_area` | stop below this overlap (`0.2`); target density, `0` spreads over the whole chip (`1`); large-module area in average module areas (`50`) |
| `kraftwerk2` | `grid`, `init_iters`, `iters`, `cg_tol`, `cg_iters`, `trace_every`, `report_every` | potential grid (`0` = automatic), initial-placement rounds, iteration limit, solver and reporting settings |
| `abacus` | `max_row_dist`, `min_subrow_sites` | legalizer settings |
| `abacus`, `tetris` | `frames` | frames while legalizing, showing the cells placed so far at their legal positions; `0` keeps only the first and last (`24`) |
| `tetris` | `width_factor`, `left_factor`, `y_weight` | the patent's settings: cells are taken in order of x minus `width_factor` times their width (`0.5`); a cell's candidates start at x minus `left_factor` times the widest cell (`1`); the cost is dx² plus `y_weight` times dy² (`1`) |
| `ripplelg` | `max_rows`, `window_width`, `window_rows`, `window_growth`, `pg_alignment`, `matching`, `delta0`, `matching_group`, `fixed_order`, `frames` | cells up to `max_rows` rows tall are legalized by RippleLG, taller ones placed first nearest-fit (`4`); initial MGL window half-width in row heights (`8`) and half-height in rows (`2`), doubled up to `window_growth` times (`8`); even-height cells on even rows (`1`); the max-displacement matching (`1`) with its tolerated displacement in rows (`4`) and group size (`128`); the fixed-row, fixed-order min-cost flow (`1`) |
| `fastdp` | `window`, `max_iterations`, `min_improvement` | detailed placer: cells in a row whose best order is searched at once (`8`, at most `10`), limit on passes (`20`) and the gain below which it stops (`0.0002`) |
| `fastdp` | `parallel_batch` | cells whose moves are searched in parallel before they are applied (`4096`) |

</details>

## The algorithms

Each stage follows a published paper, or a patent; the guides explain them from the ground up.

| stage | algorithm | follows | guide |
| --- | --- | --- | --- |
| Global placement | ePlace (default) | Lu, Chen, Chang, Sha, Huang, Teng, Cheng, ACM TODAES 2015 | [ePlace](docs/global-placement/eplace/README.md) |
| | SimPL | Kim, Lee, Markov, IEEE TCAD 2012 and CACM 2013 | [SimPL](docs/global-placement/simpl/README.md) |
| | Kraftwerk2 | Spindler, Schlichtmann, Johannes, IEEE TCAD 2008 | [Kraftwerk2](docs/global-placement/kraftwerk2/README.md) |
| | NTUplace | Chen, Hsu, Jiang, Chang, ISPD 2005 | planned |
| Legalization | Abacus (default) | Spindler, Schlichtmann, Johannes, ISPD 2008 | [Abacus](docs/legalization/abacus/README.md) |
| | Tetris | D. Hill, US patent 6,370,673, 2002 | |
| | RippleLG, for mixed cell heights | Li, Chow, Chen, Young, Yu, DAC 2018 | |
| | least movement in order, for macros | Cong, Xie, ASP-DAC 2006 (XDP) | |
| Detailed placement | FastDP | Pan, Viswanathan, Chu, ICCAD 2005 | [FastDP](docs/detailed-placement/fastdp/README.md) |

A design with movable macros is placed in steps. First everything is placed together. Then the macros
alone are legalized: macros that overlap keep their order, left to right or bottom to top, and move apart
by the least total distance. ePlace and SimPL hold them there and place the other cells again around them,
starting from where they are.

## Benchmarks

Wirelength (HPWL, in millions) of the default flow on the ISPD 2005 contest designs, next to the
results other placers published. Lower is better. Every KTPlace result passes the contest's own
evaluator.

| design | KTPlace | RePlAce | DREAMPlace + ABCDPlace | ePlace | POLAR | SimPL |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| adaptec1 | **71.90** | 73.01 | 73.21 | 74.63 | 77.21 | 77.42 |
| adaptec2 | **80.70** | 81.45 | 82.03 | 84.84 | 86.16 | 91.01 |
| adaptec3 | **188.10** | 190.45 | 193.21 | 194.57 | 201.30 | 203.84 |
| adaptec4 | **170.73** | 172.22 | 174.41 | 179.02 | 182.37 | 184.70 |
| bigblue1 | 89.08 | **89.05** | 89.45 | 90.99 | 94.67 | 94.66 |
| bigblue2 | **134.25** | 136.67 | 136.92 | 141.83 | 143.85 | 145.87 |
| bigblue3 | **296.50** | 298.61 | 304.17 | 308.77 | 324.53 | 351.55 |
| bigblue4 | **735.85** | 740.57 | 744.42 | 753.20 | 781.06 | 790.28 |
| geometric mean | 1.00× | 1.010× | 1.018× | 1.039× | 1.071× | 1.097× |

Sources: RePlAce (Cheng et al., IEEE TCAD 2019), DREAMPlace with ABCDPlace (Lin et al., IEEE TCAD 2020),
ePlace and POLAR (Lu et al., ACM TODAES 2015, Table II), SimPL (Kim, Lee, Markov, CACM 2013, Table 1).

[`benchmark/bm_status.md`](benchmark/bm_status.md) lists every design: the fenced ISPD 2015 designs
against DREAMPlace 3.0, and the ICCAD04 designs with movable macros, where the average wirelength is
12% below Kraftwerk2's published results and 11% below NTUplace3's.

ISPD 2005, ICCAD04 and ISPD 2015 are committed, gzipped, under `benchmark/bookshelf/` and
`benchmark/lefdef/`; the rest can be downloaded (see [benchmark/README.md](benchmark/README.md)).
CI places `adaptec1` and `ibm01`.

```sh
python3 benchmark/fetch_benchmarks.py            # fetch what is missing, e.g. ISPD 2006
```

## Building from source

The libraries (oneTBB, zlib and CImg; Dear ImGui and GLFW for the window) are git submodules
under `third_party/` and are built into the binary, so clone with `--recurse-submodules`. All you need
installed is:

| tool | version |
| --- | --- |
| C++ compiler | g++ 13+, C++23 |
| make | GNU make |
| X11 headers | only for the optional GUI (`make GUI=1`), see [Desktop GUI](#desktop-gui) |

```sh
make            # builds build/bin/ktplace
make test       # build and run every unit suite
make format     # clang-format the sources
make STATIC=1   # build-static/bin/ktplace, with glibc and libstdc++ linked in too
make docs       # preview the documentation at http://127.0.0.1:8000/KTPlace/
source ktplace.sh   # written by the build: puts ktplace on PATH
```

### Where things are

| folder in `src/` | holds |
| --- | --- |
| `kt_*.cc` | the program: command line, batch run, shell, Tcl flow commands and the flow manager |
| `datamodel/` | `ktDM`, the shared design: netlist, rows, fences, wirelength and the legality check |
| `io/` | the Bookshelf and LEF/DEF readers and the `.pl` writer |
| `globalPlacer/`, `legalizer/`, `detailPlacer/` | one folder per algorithm |
| `solver/` | conjugate gradient, Poisson, network simplex and assignment solvers |
| `visualization/`, `gui/` | the pictures; the window |
| `tcl/`, `geometry/`, `util/` | the Tcl interpreter; points, boxes and intervals; options, logging and timers |

## Install a release

Each [release](https://github.com/coherent17/KTPlace/releases) ships three Linux x86-64 builds of the
same engine:

| archive | runs on | needs |
| --- | --- | --- |
| `ktplace-vX.Y.Z-linux-x86_64-static.tar.gz` | any x86-64 Linux | nothing: everything, the C/C++ runtimes included, is linked in |
| `ktplace-vX.Y.Z-linux-x86_64.tar.gz` | Ubuntu 24.04 or newer | nothing beyond the base system (glibc 2.38+, libstdc++ from GCC 13.2+) |
| `ktplace-vX.Y.Z-x86_64.AppImage` | Ubuntu 24.04, Debian 13, Fedora 39 or newer | nothing beyond the desktop itself: the build with the window |

The AppImage is the one with the desktop GUI. Started without arguments it opens the window; with
arguments it is the same command line:

```sh
chmod +x ktplace-v1.1.0-x86_64.AppImage
./ktplace-v1.1.0-x86_64.AppImage                                   # the GUI
./ktplace-v1.1.0-x86_64.AppImage benchmark/bookshelf/ICCAD04/ibm01 -w output/ibm01
```

On a system without FUSE, set `APPIMAGE_EXTRACT_AND_RUN=1` first. The tarballs are command-line
only:

```sh
sha256sum -c ktplace-v1.1.0-linux-x86_64-static.tar.gz.sha256
tar -xzf ktplace-v1.1.0-linux-x86_64-static.tar.gz
source ktplace-v1.1.0-linux-x86_64-static/ktplace.sh
ktplace --version
```

## Contributing

Tests and formatting need Boost.Test and clang-format (`libboost-test-dev clang-format` on Ubuntu). Work on a branch and open a PR; CI must pass. Enable the
pre-commit hook once (format check and unit tests; skip with `KTPLACE_SKIP_HOOKS=1`):

```sh
make hooks
```

Placements are deterministic, so a change that should not move results must leave `placed.pl`
byte-identical on adaptec1 and ibm01 against main. A change that does should say by how much in
[`benchmark/bm_status.md`](benchmark/bm_status.md). Conventions are in [CLAUDE.md](CLAUDE.md).

## License

KTPlace is released under the [MIT License](LICENSE). The window's fonts (Inter, JetBrains Mono and
the Lucide icons) are in `src/gui/fonts/` with their own licences.
