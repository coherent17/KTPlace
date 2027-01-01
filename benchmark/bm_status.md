# KTPlace benchmark status

Generated 2027-01-01 21:09 CST at commit 518c7dc CLAUDE.md and README: the solver folders.

HPWL is after detailed placement; *legal* is the verdict of ktplace's independent placement check.

Times are from runs that shared the machine (16 threads) with one or two others, so they are longer than a run alone.

## ISPD 2005 vs SimPL

| design | ours | legal | time | SimPL | ours vs SimPL |
|---|---|---|---|---|---|
| adaptec1 | 7.192e+07 | PASS | 22.5 s | 7.687e+07 | -6.4% |
| adaptec2 | 8.068e+07 | PASS | 26.1 s | 9.037e+07 | -10.7% |
| adaptec3 | 1.881e+08 | PASS | 51.6 s | 2.064e+08 | -8.9% |
| adaptec4 | 1.707e+08 | PASS | 63.1 s | 1.860e+08 | -8.2% |
| bigblue1 | 8.908e+07 | PASS | 28.3 s | 9.585e+07 | -7.1% |
| bigblue2 | 1.343e+08 | PASS | 54.1 s | 1.436e+08 | -6.5% |
| bigblue3 | 2.966e+08 | PASS | 161.4 s | 3.362e+08 | -11.8% |
| bigblue4 | 7.358e+08 | PASS | 211.3 s | 7.968e+08 | -7.6% |

Geomean gap to SimPL: -8.4% over 8 design(s).

## ISPD 2015 vs DREAMPlace 3.0 (fenced designs)

| design | fences | ours | legal | time | Eh?Placer | NTUplace4dr | DREAMPlace 3.0 | ours vs DP3 | ours vs NTU4dr |
|---|---|---|---|---|---|---|---|---|---|
| mgc_des_perf_a | 4 | 1.640e+09 | PASS | 10.4 s | 2.690e+09 | 2.440e+09 | 2.230e+09 | -26.5% | -32.8% |
| mgc_des_perf_b | 12 | 1.312e+09 | PASS | 13.0 s | 1.770e+09 | 2.000e+09 | 1.800e+09 | -27.1% | -34.4% |
| mgc_edit_dist_a | 1 | 3.460e+09 | PASS | 10.2 s | 5.080e+09 | 4.910e+09 | 4.260e+09 | -18.8% | -29.5% |
| mgc_matrix_mult_b | 3 | 2.858e+09 | PASS | 24.7 s | 3.820e+09 | 3.640e+09 | 3.160e+09 | -9.6% | -21.5% |
| mgc_matrix_mult_c | | not in benchmark/ | | | 3.710e+09 | 3.480e+09 | 3.060e+09 | | |
| mgc_pci_bridge32_a | 4 | 3.085e+08 | PASS | 4.4 s | 4.100e+08 | 4.720e+08 | 3.880e+08 | -20.5% | -34.6% |
| mgc_pci_bridge32_b | 3 | 4.802e+08 | PASS | 5.2 s | 8.140e+08 | 6.980e+08 | 6.360e+08 | -24.5% | -31.2% |
| mgc_superblue11_a | 4 | 3.228e+10 | PASS | 130.5 s | 3.930e+10 | 4.000e+10 | 3.510e+10 | -8.0% | -19.3% |
| mgc_superblue16_a | 2 | 2.352e+10 | PASS | 93.3 s | 2.860e+10 | 2.940e+10 | 2.690e+10 | -12.6% | -20.0% |

Geomean gap to DREAMPlace 3.0: -18.7% over 8 design(s).

### Other ISPD 2015 designs (no published HPWL)

| design | ours | legal | time |
|---|---|---|---|
| mgc_des_perf_1 | 1.041e+09 | PASS | 7.7 s |
| mgc_fft_1 | 3.747e+08 | PASS | 2.9 s |
| mgc_fft_2 | 3.181e+08 | PASS | 3.6 s |
| mgc_fft_a | 5.486e+08 | PASS | 3.4 s |
| mgc_fft_b | 7.292e+08 | PASS | 3.2 s |
| mgc_matrix_mult_1 | 1.953e+09 | PASS | 17.9 s |
| mgc_matrix_mult_a | 2.778e+09 | PASS | 20.6 s |
| mgc_superblue12 | 2.103e+10 | PASS | 196.0 s |

## ICCAD04 mixed-size vs Kraftwerk2 and NTUplace3

| design | ours | legal | time | Kraftwerk2 | NTUplace3 | ours vs K2 |
|---|---|---|---|---|---|---|
| dma | 3.869e+08 | PASS | 2.1 s | – | – | – |
| dsp1 | 8.211e+08 | PASS | 4.7 s | – | – | – |
| dsp2 | 8.250e+08 | PASS | 4.3 s | – | – | – |
| ibm01 | 1.998e+06 | PASS | 2.4 s | 2.240e+06 | 2.170e+06 | -10.8% |
| ibm02 | 4.291e+06 | PASS | 2.8 s | 4.900e+06 | 4.630e+06 | -12.4% |
| ibm03 | 5.820e+06 | PASS | 3.1 s | 6.610e+06 | 6.650e+06 | -12.0% |
| ibm04 | 6.587e+06 | PASS | 3.1 s | 7.630e+06 | 7.210e+06 | -13.7% |
| ibm05 | 9.046e+06 | PASS | 2.6 s | 9.790e+06 | 9.660e+06 | -7.6% |
| ibm06 | 5.278e+06 | PASS | 3.4 s | 6.110e+06 | 5.940e+06 | -13.6% |
| ibm07 | 8.977e+06 | PASS | 7.3 s | 1.042e+07 | 9.900e+06 | -13.9% |
| ibm08 | 1.061e+07 | PASS | 7.8 s | 1.297e+07 | 1.229e+07 | -18.2% |
| ibm09 | 1.063e+07 | PASS | 9.8 s | 1.198e+07 | 1.200e+07 | -11.3% |
| ibm10 | 2.500e+07 | PASS | 11.3 s | 3.015e+07 | 2.849e+07 | -17.1% |
| ibm11 | 1.558e+07 | PASS | 10.6 s | 1.759e+07 | 1.754e+07 | -11.4% |
| ibm12 | 2.852e+07 | PASS | 10.4 s | 3.142e+07 | 3.207e+07 | -9.2% |
| ibm13 | 2.000e+07 | PASS | 13.1 s | 2.248e+07 | 2.216e+07 | -11.0% |
| ibm14 | 3.170e+07 | PASS | 26.0 s | 3.513e+07 | 3.536e+07 | -9.8% |
| ibm15 | 4.103e+07 | PASS | 29.5 s | 4.758e+07 | 4.538e+07 | -13.8% |
| ibm16 | 4.719e+07 | PASS | 31.7 s | 5.417e+07 | 5.759e+07 | -12.9% |
| ibm17 | 5.861e+07 | PASS | 33.0 s | 6.663e+07 | 6.673e+07 | -12.0% |
| ibm18 | 3.755e+07 | PASS | 39.1 s | 4.236e+07 | 4.158e+07 | -11.3% |
| risc1 | 1.162e+09 | PASS | 3.7 s | – | – | – |
| risc2 | 1.156e+09 | PASS | 4.3 s | – | – | – |

Geomean gap to Kraftwerk2: -12.4% over 18 design(s).

The I/O pads of `dma`, `dsp1`, `dsp2`, `risc1` and `risc2` have no size in their files and are read as points; results from before the pads were read are shorter and not comparable.

## Sources

- SimPL: Kim, Lee, Markov, SimPL, IEEE TCAD 2012, Table I (legal HPWL after FastPlace-DP and Capo cell flipping; flipping is not allowed by the ISPD 2005 contest)
- DREAMPlace 3.0: Gu et al., DREAMPlace 3.0, ICCAD 2020, Table 1 (legal HPWL with fence regions; Eh?Placer, NTUplace4dr and DREAMPlace 3.0). Those placers also keep the density below each design's limit for routing, which KTPlace does not, so the gap flatters KTPlace.
- Kraftwerk2, NTUplace3: Spindler, Schlichtmann, Johannes, Kraftwerk2, IEEE TCAD 2008, Table IV(a) (mixed-size designs, macros movable)
