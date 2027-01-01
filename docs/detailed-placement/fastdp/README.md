[Documentation home](../../README.md)

# FastDP

A guided reading of **"An Efficient and Effective Detailed Placement Algorithm"**, Min Pan, Natarajan
Viswanathan and Chris Chu, *ICCAD* 2005, pages 48–55 ([link](../../references.md)). The placer is known as
FastDP, for FastPlace-DP.

FastDP is a detailed placer: it shortens the wires of a *legal* placement and keeps it legal, with four
techniques. **Global Swap** moves a cell to the region where its wires are shortest, in exchange for a cell or
a gap there. **Vertical Swap** moves it one row towards that region. **Local Re-ordering** tries every order of
three neighbouring cells. **Single-Segment Clustering** slides the cells of a row, in their order, to their
best positions. The first three repeat until the wirelength stops improving; clustering runs before and after.

**Read first:** [Foundations](../../foundations/README.md) chapters 1 and 2. Clustering is the idea of
[Abacus, chapter 3](../../legalization/abacus/03-clusters-and-dynamic-programming.md), with another goal.

| # | Chapter | What you learn | Paper |
| --- | --- | --- | --- |
| 1 | [Detailed placement and the FastDP flow](01-the-flow.md) | what detailed placement may change, segments, the four techniques, Figure 1 | §I, §II |
| 2 | [The optimal region and Global Swap](02-global-swap.md) | the median rule, the overlap penalties, the benefit of a swap | §III-A, Figures 2–3, Table I |
| 3 | [Vertical Swap and Local Re-ordering](03-vertical-swap-and-reordering.md) | moving one row at a time, trying all orders of three cells | §III-B, §III-C |
| 4 | [Single-Segment Clustering](04-single-segment-clustering.md) | the fixed-order segment problem, bounds, the clustering algorithm and its proof | §III-D, Figures 4–5, Table II |
| 5 | [Results](05-results.md) | the IBM and ISPD 2005 comparisons with Fengshui, rowIroning and Domino | §IV, Tables III–VI |

The [glossary](../../glossary.md#fastdp) has every symbol, and the algorithm in a few lines.
