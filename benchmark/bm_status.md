# KTPlace benchmark status

Generated 2027-01-01 07:39 CST at commit b9d43aa Place macros and cells together, then the cells around the legal macros.

HPWL is after detailed placement; *legal* is the verdict of ktplace's independent placement check.

Times are from runs that shared the machine (16 threads) with one or two others, so they are longer than a run alone.

## ISPD 2005 vs SimPL

| design | ours | legal | time | SimPL | ours vs SimPL |
|---|---|---|---|---|---|
| adaptec1 | 7.672e+07 | PASS | 45.9 s | 7.687e+07 | -0.2% |
| adaptec2 | 8.719e+07 | PASS | 59.1 s | 9.037e+07 | -3.5% |
| adaptec3 | 2.033e+08 | PASS | 72.9 s | 2.064e+08 | -1.5% |
| adaptec4 | 1.802e+08 | PASS | 73.6 s | 1.860e+08 | -3.1% |
| bigblue1 | 9.546e+07 | PASS | 197.1 s | 9.585e+07 | -0.4% |
| bigblue2 | 1.421e+08 | PASS | 53.1 s | 1.436e+08 | -1.0% |
| bigblue3 | 3.189e+08 | PASS | 386.3 s | 3.362e+08 | -5.1% |
| bigblue4 | 7.836e+08 | PASS | 612.0 s | 7.968e+08 | -1.7% |

Geomean gap to SimPL: -2.1% over 8 design(s).

## ISPD 2015 vs DREAMPlace 3.0 (fenced designs)

| design | fences | ours | legal | time | Eh?Placer | NTUplace4dr | DREAMPlace 3.0 | ours vs DP3 | ours vs NTU4dr |
|---|---|---|---|---|---|---|---|---|---|
| mgc_des_perf_a | 4 | 1.909e+09 | PASS | 16.3 s | 2.690e+09 | 2.440e+09 | 2.230e+09 | -14.4% | -21.8% |
| mgc_des_perf_b | 12 | 1.664e+09 | PASS | 19.3 s | 1.770e+09 | 2.000e+09 | 1.800e+09 | -7.6% | -16.8% |
| mgc_edit_dist_a | 1 | 3.739e+09 | PASS | 27.7 s | 5.080e+09 | 4.910e+09 | 4.260e+09 | -12.2% | -23.8% |
| mgc_matrix_mult_b | 3 | 3.177e+09 | PASS | 9.7 s | 3.820e+09 | 3.640e+09 | 3.160e+09 | +0.5% | -12.7% |
| mgc_matrix_mult_c | | not in benchmark/ | | | 3.710e+09 | 3.480e+09 | 3.060e+09 | | |
| mgc_pci_bridge32_a | 4 | 3.763e+08 | PASS | 3.1 s | 4.100e+08 | 4.720e+08 | 3.880e+08 | -3.0% | -20.3% |
| mgc_pci_bridge32_b | 3 | 5.209e+08 | PASS | 2.7 s | 8.140e+08 | 6.980e+08 | 6.360e+08 | -18.1% | -25.4% |
| mgc_superblue11_a | 4 | 3.681e+10 | PASS | 254.5 s | 3.930e+10 | 4.000e+10 | 3.510e+10 | +4.9% | -8.0% |
| mgc_superblue16_a | 2 | 2.494e+10 | PASS | 125.3 s | 2.860e+10 | 2.940e+10 | 2.690e+10 | -7.3% | -15.2% |

Geomean gap to DREAMPlace 3.0: -7.4% over 8 design(s).

### Other ISPD 2015 designs (no published HPWL)

| design | ours | legal | time |
|---|---|---|---|
| mgc_des_perf_1 | 1.171e+09 | PASS | 19.8 s |
| mgc_fft_1 | 3.940e+08 | PASS | 7.7 s |
| mgc_fft_2 | 3.343e+08 | PASS | 3.2 s |
| mgc_fft_a | 5.642e+08 | PASS | 2.2 s |
| mgc_fft_b | 7.525e+08 | PASS | 2.6 s |
| mgc_matrix_mult_1 | 2.101e+09 | PASS | 52.2 s |
| mgc_matrix_mult_a | 2.986e+09 | PASS | 18.0 s |
| mgc_superblue12 | 2.540e+10 | PASS | 655.5 s |

## ICCAD04 mixed-size vs Kraftwerk2 and NTUplace3

| design | ours | legal | time | Kraftwerk2 | NTUplace3 | ours vs K2 |
|---|---|---|---|---|---|---|
| dma | 3.852e+08 | PASS | 3.1 s | – | – | – |
| dsp1 | 8.120e+08 | PASS | 5.9 s | – | – | – |
| dsp2 | 7.842e+08 | PASS | 5.4 s | – | – | – |
| ibm01 | 2.376e+06 | PASS | 2.1 s | 2.240e+06 | 2.170e+06 | +6.1% |
| ibm02 | 5.097e+06 | PASS | 5.0 s | 4.900e+06 | 4.630e+06 | +4.0% |
| ibm03 | 6.699e+06 | PASS | 6.4 s | 6.610e+06 | 6.650e+06 | +1.4% |
| ibm04 | 7.772e+06 | PASS | 6.8 s | 7.630e+06 | 7.210e+06 | +1.9% |
| ibm05 | 9.633e+06 | PASS | 8.9 s | 9.790e+06 | 9.660e+06 | -1.6% |
| ibm06 | 5.902e+06 | PASS | 9.4 s | 6.110e+06 | 5.940e+06 | -3.4% |
| ibm07 | 1.025e+07 | PASS | 14.4 s | 1.042e+07 | 9.900e+06 | -1.6% |
| ibm08 | 1.243e+07 | PASS | 19.7 s | 1.297e+07 | 1.229e+07 | -4.2% |
| ibm09 | 1.199e+07 | PASS | 20.0 s | 1.198e+07 | 1.200e+07 | +0.1% |
| ibm10 | 2.920e+07 | PASS | 21.5 s | 3.015e+07 | 2.849e+07 | -3.2% |
| ibm11 | 1.844e+07 | PASS | 27.7 s | 1.759e+07 | 1.754e+07 | +4.8% |
| ibm12 | 3.295e+07 | PASS | 27.7 s | 3.142e+07 | 3.207e+07 | +4.9% |
| ibm13 | 2.244e+07 | PASS | 28.7 s | 2.248e+07 | 2.216e+07 | -0.2% |
| ibm14 | 3.496e+07 | PASS | 69.5 s | 3.513e+07 | 3.536e+07 | -0.5% |
| ibm15 | 4.657e+07 | PASS | 104.2 s | 4.758e+07 | 4.538e+07 | -2.1% |
| ibm16 | 5.545e+07 | PASS | 134.4 s | 5.417e+07 | 5.759e+07 | +2.4% |
| ibm17 | 6.614e+07 | PASS | 128.5 s | 6.663e+07 | 6.673e+07 | -0.7% |
| ibm18 | 4.159e+07 | PASS | 83.0 s | 4.236e+07 | 4.158e+07 | -1.8% |
| risc1 | 1.346e+09 | PASS | 9.5 s | – | – | – |
| risc2 | 1.408e+09 | PASS | 8.2 s | – | – | – |

Geomean gap to Kraftwerk2: +0.3% over 18 design(s).

## Sources

- SimPL: Kim, Lee, Markov, SimPL, IEEE TCAD 2012, Table I (legal HPWL after FastPlace-DP and Capo cell flipping; flipping is not allowed by the ISPD 2005 contest)
- DREAMPlace 3.0: Gu et al., DREAMPlace 3.0, ICCAD 2020, Table 1 (legal HPWL with fence regions; Eh?Placer, NTUplace4dr and DREAMPlace 3.0). Those placers also keep the density below each design's limit for routing, which KTPlace does not, so the gap flatters KTPlace.
- Kraftwerk2, NTUplace3: Spindler, Schlichtmann, Johannes, Kraftwerk2, IEEE TCAD 2008, Table IV(a) (mixed-size designs, macros movable)
