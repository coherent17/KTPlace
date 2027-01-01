[Documentation home](../../README.md)

# ePlace

A guided reading of **"ePlace: Electrostatics-Based Placement Using Fast Fourier
Transform and Nesterov's Method"**, Jingwei Lu, Pengwen Chen, Chin-Chih Chang, Lu Sha,
Dennis Jen-Hsin Huang, Chin-Chi Teng and Chung-Kuan Cheng, *ACM Transactions on Design
Automation of Electronic Systems* 20(2), article 17, February 2015. See
[references](../../references.md) for the link.

**In one paragraph.** ePlace is a nonlinear global placer: it writes wirelength and
crowding as one smooth function of all the cell positions and walks downhill on it.
Its idea is how crowding is measured. Every cell is a **positive electric charge** as
large as its area. Charges that sit on top of each other repel, and a placement whose
density is even everywhere has zero **electric energy**. So the energy is the crowding
cost, and the electric force on a cell is exactly the direction in which that cost falls
fastest. The field comes from Poisson's equation, which the fast Fourier transform
solves in a moment, and Nesterov's method does the walking, with a step length that
costs nothing to find.

**Where it sits in the flow.** ePlace is a global placer. The paper starts it from a
placement with minimal quadratic wirelength and hands its result to a legalizer and a
detailed placer ([chapter 5](05-the-loop-and-results.md)).

## Read first

[Foundations](../../foundations/README.md) chapter 1 (the problem), §2.5 (the gradient)
and chapter 6, which introduces density, the potential and Poisson's equation. Chapter 4
explains going downhill and preconditioning, which
[chapter 4](04-nesterov.md) builds on.

## Chapters

| # | Chapter | What you learn | Paper |
| --- | --- | --- | --- |
| 1 | [A wirelength with a slope](01-smooth-wirelength.md) | why HPWL cannot be walked down, the weighted average, $\gamma$, one cost with a penalty factor $\lambda$ | §2, eq. (1)–(10) |
| 2 | [Cells as electric charges](02-cells-as-charges.md) | energy as the crowding cost, force as its slope, fillers, dark nodes, density scaling | §3, eq. (11)–(16) |
| 3 | [The field from cosine waves](03-the-field.md) | a Poisson equation with exactly one answer, solving it with the FFT, cells smaller than a bin | §4, eq. (17)–(25) |
| 4 | [Nesterov's method](04-nesterov.md) | momentum, a step length for free, preconditioning | §5, eq. (26)–(33) |
| 5 | [The loop and the results](05-the-loop-and-results.md) | grid, $\lambda$ and $\gamma$ from step to step, when to stop, the benchmark results | §6, §7, eq. (34)–(38) |

```mermaid
flowchart LR
    f["Foundations 1, 2, 4, 6"]:::found --> e1["1 · Smooth wirelength"]:::simpl
    e1 --> e2["2 · Cells as charges"]:::simpl
    e2 --> e3["3 · The field"]:::simpl
    e3 --> e4["4 · Nesterov"]:::simpl
    e4 --> e5["5 · Loop and results"]:::simpl
    classDef io fill:#fef3c7,stroke:#d97706,color:#451a03
    classDef stage fill:#ccfbf1,stroke:#0f766e,color:#042f2e
    classDef found fill:#e0e7ff,stroke:#4f46e5,color:#1e1b4b
    classDef simpl fill:#fce7f3,stroke:#db2777,color:#500724
    classDef mov fill:#dbeafe,stroke:#2563eb,color:#172554
    classDef fixed fill:#e5e7eb,stroke:#374151,color:#111827
```

**ePlace in ten lines.**

1. Place the cells for minimal quadratic wirelength and scatter filler cells over the free space.
2. Set $\lambda$ so that the wires' pull and the electric push are equally strong.
3. Repeat until less than 10% of the cell area is in overfull bins:
4. Add up the charge of cells, fillers, macros and dark nodes in every bin.
5. Turn it into an electric field with a few fast Fourier transforms.
6. Take the slope of the smooth wirelength, and $\lambda$ times the slope of the energy.
7. Divide every cell's slope by its number of nets plus $\lambda$ times its charge.
8. Move along it with Nesterov's method; the last two slopes tell how far.
9. Raise $\lambda$, and sharpen the wirelength as the overflow falls.
10. Drop the fillers and hand the result to legalization.
