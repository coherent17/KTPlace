# Benchmarks

| suite | designs | published by |
| --- | --- | --- |
| `bookshelf/ISPD_2005` | `adaptec1`–`adaptec4`, `bigblue1`–`bigblue4` | [ISPD 2005 contest](https://www.ispd.cc/contests/05/contest.htm) |
| `bookshelf/ISPD06` | `adaptec5`, `newblue1`–`newblue7` | [ISPD 2006 contest](https://www.ispd.cc/contests/06/contest.html) |
| `bookshelf/ICCAD04` | `ibm01`–`ibm18` | [ICCAD04, IBM-MSwPins](https://vlsicad.eecs.umich.edu/BK/ICCAD04bench/ibmMSWpinsICCAD04Bench_BOOKSHELF.tar.gz) |
| `bookshelf/ICCAD04` | `dma`, `dsp1`, `dsp2`, `risc1`, `risc2` | [ICCAD04, Faraday](https://vlsicad.eecs.umich.edu/BK/ICCAD04bench/FARADAY_ICCAD04Bench.tar.gz) |
| `lefdef/ISPD_2015` | 16 designs `mgc_*` | [ISPD 2015 contest](https://www.ispd.cc/contests/15/web/benchmarks/ispd_2015_contest_benchmark.tgz) |

Each design has its own folder of gzipped files, which ktplace reads as they are. Everything but ISPD 2006
is committed (about 245 MB). To download what is missing from its publisher, evaluators included:

```sh
python3 benchmark/fetch_benchmarks.py                                  # everything
python3 benchmark/fetch_benchmarks.py --suite ICCAD04 --design ibm01   # one design
python3 benchmark/fetch_benchmarks.py --list                           # what there is
```

[`bm_status.md`](bm_status.md) has our wirelength, legality and run time for every design, next to published
results. CI places `adaptec1` and `ibm01`, which has 246 movable macros, twice each: the results must be
legal, and both runs must write the same bytes.

## Evaluators

**ISPD 2005.** `evaluate.sh` runs the contest's own scripts: `hpwl.pl` for the wirelength and `legal2.pl`
for legality (`legal.pl` is an older version). It fails if the placement has a legality error.

```sh
benchmark/bookshelf/ISPD_2005/evaluator/evaluate.sh benchmark/bookshelf/ISPD_2005/adaptec1 output/adaptec1/placed.pl
```

**ISPD 2006.** The scripts are downloaded with the designs. The score is the wirelength, raised where a
120 × 120 bin grid is fuller than the design's target density:

    scaled HPWL = HPWL * (1 + scaled overflow per bin / 100)

| target density | designs |
| --- | --- |
| 0.5 | `adaptec5`, `newblue4`, `newblue5` |
| 0.8 | `newblue1`, `newblue3`, `newblue6`, `newblue7` |
| 0.9 | `newblue2` |

**ISPD 2015.** The contest scored a routed design with a tool that was never released. The
`placement_checker` it did publish only tells whether a placement DEF is well formed and legal.

**ICCAD04** has no evaluator.
