[Documentation home](../../README.md)

# SimPL

A guided reading of **"SimPL: An Algorithm for Placing VLSI Circuits"**, Myung-Chul Kim, Dong-Jin Lee and
Igor L. Markov, *Communications of the ACM* 56(6), June 2013; the original version is in IEEE TCAD, January
2012 ([links](../../references.md)).

SimPL is a global placer that keeps two placements at once. The *lower bound* minimizes wirelength by solving
a linear system and ignores overlap. The *upper bound* spreads that solution into an almost legal placement
(*look-ahead legalization*). In every iteration an imaginary spring ties each cell to its upper-bound place;
the springs get stiffer and pull the two placements together. When they are close, the upper bound is the
result.

**Read first:** [Foundations](../../foundations/README.md) chapters 1 to 5. Chapters 3 to 5 cover the paper's
own background section (§2).

| # | Chapter | What you learn | Paper |
| --- | --- | --- | --- |
| 1 | [The SimPL idea and initial placement](01-the-simpl-idea.md) | the lower-bound and upper-bound placements, the overall flow | §3, §4.1, Figure 2 |
| 2 | [Look-ahead legalization](02-look-ahead-legalization.md) | Algorithm 1: over-filled bins, cutlines, nonlinear scaling | §4.2, Figures 3–5 |
| 3 | [Anchors and convergence](03-anchors-and-convergence.md) | pseudonets, the α schedule, the main loop, when it stops | §4.3, Figures 6–8 |
| 4 | [Speed, results and parallelism](04-speed-results-parallelism.md) | complexity, benchmark results, multi-threading | §4.4, §5, §6, Table 1 |

The [glossary](../../glossary.md) has every symbol, and the algorithm in ten lines.
