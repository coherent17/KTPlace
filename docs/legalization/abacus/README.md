[Documentation home](../../README.md)

# Abacus

A guided reading of **"Abacus: Fast Legalization of Standard Cell Circuits with Minimal Movement"**, Peter
Spindler, Ulf Schlichtmann and Frank M. Johannes, *ISPD* 2008, pages 47–53 ([link](../../references.md)).

Abacus is a legalizer: it moves every cell of a global placement onto a row, without overlap, and as little
as possible. Like the older Tetris method it sorts the cells by x, places them one at a time and keeps the
cheapest row. The difference is inside the row: with every cell added, **PlaceRow** places *all* cells of that
row again so that their total squared movement is minimal, in one pass from left to right. The cells move about
30% less than with Tetris, for 7% more total placement time.

**Read first:** [Foundations](../../foundations/README.md) chapters 1 and 2. Abacus needs no linear algebra.

| # | Chapter | What you learn | Paper |
| --- | --- | --- | --- |
| 1 | [Legalization, Tetris and the Abacus loop](01-legalization-and-tetris.md) | what legalization asks for, why Tetris moves cells too far, Algorithm 1 | §1, §2, Figure 1 |
| 2 | [PlaceRow: one row as a quadratic program](02-placerow.md) | the row problem, abutting cells, the one-line solution $x = q_c / e_c$ | §3, Tables 1–2 |
| 3 | [Clusters and dynamic programming](03-clusters-and-dynamic-programming.md) | Algorithm 2: AddCell, AddCluster, Collapse, a worked row | §4, Table 3 |
| 4 | [Complexity and results](04-complexity-and-results.md) | $O(N_r)$ per row, $O(N^2)$ worst case, $\Theta(N^{1.19})$ in practice, the IBM-PLACE results | §5, §6, Table 4 |

The [glossary](../../glossary.md#abacus) has every symbol, and the algorithm in a few lines.
