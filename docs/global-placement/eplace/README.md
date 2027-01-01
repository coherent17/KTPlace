[Documentation home](../../README.md)

# ePlace

A guided reading of **"ePlace: Electrostatics-Based Placement Using Fast Fourier Transform and Nesterov's
Method"**, Jingwei Lu, Pengwen Chen, Chin-Chih Chang, Lu Sha, Dennis Jen-Hsin Huang, Chin-Chi Teng and
Chung-Kuan Cheng, *ACM Transactions on Design Automation of Electronic Systems* 20(2), article 17, February
2015 ([link](../../references.md)).

ePlace is a global placer. It writes wirelength and crowding as one smooth function of all the cell positions
and walks downhill on it. Every cell is a positive **electric charge** as large as its area: cells on top of
each other repel, and when the density is even everywhere the electric energy is zero. So the energy is the
crowding cost, and the force on a cell points where that cost falls fastest. The fast Fourier transform finds
the field, and Nesterov's method takes the steps.

**Read first:** [Foundations](../../foundations/README.md) chapters 1, 4 and 6, and §2.5 on the gradient.

| # | Chapter | What you learn | Paper |
| --- | --- | --- | --- |
| 1 | [A wirelength with a slope](01-smooth-wirelength.md) | why HPWL cannot be walked down, the weighted average, $\gamma$, one cost with a penalty factor $\lambda$ | §2, eq. (1)–(10) |
| 2 | [Cells as electric charges](02-cells-as-charges.md) | energy as the crowding cost, force as its slope, fillers, dark nodes, density scaling | §3, eq. (11)–(16) |
| 3 | [The field from cosine waves](03-the-field.md) | a Poisson equation with exactly one answer, solving it with the FFT, cells smaller than a bin | §4, eq. (17)–(25) |
| 4 | [Nesterov's method](04-nesterov.md) | momentum, a step length for free, preconditioning | §5, eq. (26)–(33) |
| 5 | [The loop and the results](05-the-loop-and-results.md) | grid, $\lambda$ and $\gamma$ from step to step, when to stop, the benchmark results | §6, §7, eq. (34)–(38) |

The [glossary](../../glossary.md#eplace) has every symbol, and the algorithm in a few lines.
