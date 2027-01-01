[Documentation home](../../README.md)

# Kraftwerk2

A guided reading of **"Kraftwerk2 – A Fast Force-Directed Quadratic Placement Approach Using an Accurate Net
Model"**, Peter Spindler, Ulf Schlichtmann and Frank M. Johannes, *IEEE Transactions on Computer-Aided Design*
27(8), August 2008 ([link](../../references.md)).

Kraftwerk2 is a global placer. Like SimPL it measures wire with the Bound2Bound net model and solves one
linear system per axis and iteration, but it never legalizes along the way. It adds two forces to the wire
springs instead. A **hold force** cancels the wires' pull, so the cells would stay where they are. A **move
force** pulls each cell toward a *target point*, downhill on a potential that comes from the cell density by
Poisson's equation. It stops when less than 20% of the cell area overlaps.

**Read first:** [Foundations](../../foundations/README.md) chapters 3 to 6.

| # | Chapter | What you learn | Paper |
| --- | --- | --- | --- |
| 1 | [Three forces and one equation](01-forces.md) | net, hold and move force; the core system $(C + \mathring C)\Delta x = -\mathring C\,\Phi_x$ | §IV, §V-B to V-D, eq. (15)–(30) |
| 2 | [Density, potential and target points](02-density-and-potential.md) | supply and demand, Poisson's equation, large modules, the target density | §V-A, §VIII, §IX, eq. (19)–(26), (33)–(34) |
| 3 | [Quality control and convergence](03-quality-control.md) | the move-force weights, the movement target $\mu_T$, the overlap $\Omega$, why it converges, the whole loop | §VI, §VII, §X, eq. (31)–(40) |
| 4 | [Final placement, results and complexity](04-results.md) | legalization afterwards, Bound2Bound against clique and star, the benchmark results, runtime growth | §III-A, §VI, §XI, Tables I–IV |

The [glossary](../../glossary.md#kraftwerk2) has every symbol, and the algorithm in a few lines.
