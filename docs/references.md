[Documentation home](README.md)

# References

The papers the guides follow. The guides explain them in their own words, so the
papers themselves are not part of this repository; follow the links.

## Global placement

- **ePlace.** J. Lu, P. Chen, C.-C. Chang, L. Sha, D. J.-H. Huang, C.-C. Teng,
  C.-K. Cheng. "ePlace: Electrostatics-Based Placement Using Fast Fourier Transform
  and Nesterov's Method." *ACM Transactions on Design Automation of Electronic
  Systems* 20(2), article 17, February 2015.
  [doi:10.1145/2699873](https://doi.org/10.1145/2699873). Guide:
  [ePlace](global-placement/eplace/README.md).
- **SimPL.** M.-C. Kim, D.-J. Lee, I. L. Markov. "SimPL: An Algorithm for Placing
  VLSI Circuits." *Communications of the ACM* 56(6), 105–113, June 2013.
  [doi:10.1145/2461256.2461279](https://doi.org/10.1145/2461256.2461279).
  Original version: "SimPL: An Effective Placement Algorithm", *IEEE Transactions on
  Computer-Aided Design* 31(1), January 2012. Guide:
  [SimPL](global-placement/simpl/README.md).
- **GORDIAN** (quadratic placement with springs). J. M. Kleinhans, G. Sigl,
  F. M. Johannes, K. J. Antreich. "GORDIAN: VLSI Placement by Quadratic Programming
  and Slicing Optimization." *IEEE TCAD* 10(3), 356–365, 1991. Guide:
  [Quadratic placement](foundations/03-quadratic-placement.md).
- **Kraftwerk2** (origin of the Bound2Bound net model). P. Spindler, U. Schlichtmann,
  F. M. Johannes. "Kraftwerk2 – A Fast Force-Directed Quadratic Placement Approach
  Using an Accurate Net Model." *IEEE TCAD* 27(8), 1398–1411, 2008.
  [doi:10.1109/TCAD.2008.925783](https://doi.org/10.1109/TCAD.2008.925783). Guide:
  [Kraftwerk2](global-placement/kraftwerk2/README.md).
- **NTUplace.** T.-C. Chen, T.-C. Hsu, Z.-W. Jiang, Y.-W. Chang. "NTUplace: A Ratio
  Partitioning Based Placement Algorithm for Large-Scale Mixed-Size Designs."
  *ISPD* 2005.

## Legalization

- **Abacus.** P. Spindler, U. Schlichtmann, F. M. Johannes. "Abacus: Fast
  Legalization of Standard Cell Circuits with Minimal Movement." *ISPD* 2008, 47–53.
  [doi:10.1145/1353629.1353640](https://doi.org/10.1145/1353629.1353640). Guide:
  [Abacus](legalization/abacus/README.md).
- **XDP** (macros moved apart with constraint graphs and a linear program). J. Cong,
  M. Xie. "A Robust Detailed Placement for Mixed-Size IC Designs." *ASP-DAC* 2006,
  188–194.
- **Tetris.** D. Hill. "Method and System for High Speed Detailed Placement of Cells
  Within Integrated Circuit Designs." US Patent 6,370,673, 2002.
  [Google Patents](https://patents.google.com/patent/US6370673B1/en).

## Detailed placement

- **FastDP.** M. Pan, N. Viswanathan, C. Chu. "An Efficient and Effective Detailed
  Placement Algorithm." *ICCAD* 2005, 48–55.
  [doi:10.1109/ICCAD.2005.1560039](https://doi.org/10.1109/ICCAD.2005.1560039). Guide:
  [FastDP](detailed-placement/fastdp/README.md).
- **Single-row problem.** A. B. Kahng, P. Tucker, A. Zelikovsky. "Optimization of Linear
  Placements for Wirelength Minimization with Free Sites." *ASP-DAC* 1999, 241–244. The
  clustering optimality argument both Abacus and FastDP rely on.
- **Median rule.** S. Goto. "An Efficient Algorithm for the Two-Dimensional Placement
  Problem in Electrical Circuit Layout." *IEEE Transactions on Circuits and Systems*
  28(1), 12–18, 1981.

## Background

- C. Chu. "Placement." Chapter 11 of L.-T. Wang, Y.-W. Chang, K.-T. Cheng (eds.),
  *Electronic Design Automation: Synthesis, Verification, and Test.* Morgan Kaufmann,
  2009, 635–685.
  [doi:10.1016/B978-0-12-374364-0.50018-7](https://doi.org/10.1016/B978-0-12-374364-0.50018-7).
  A survey of the whole placement problem, by one of the FastDP authors.
- A. B. Kahng, J. Lienig, I. L. Markov, J. Hu. *VLSI Physical Design: From Graph
  Partitioning to Timing Closure.* Springer, 2011. Chapter 4 covers placement.
- Y. Saad. *Iterative Methods for Sparse Linear Systems.* SIAM, 2003. Conjugate
  gradient and preconditioning.
- L. N. Trefethen, D. Bau. *Numerical Linear Algebra.* SIAM, 1997.
