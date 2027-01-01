# KTPlace benchmark status

Generated 2027-01-01 19:53 CST at commit 14ed36f Macros are moved apart with the least total movement.

HPWL is after detailed placement; *legal* is the verdict of ktplace's independent placement check.

Times are from runs that shared the machine (16 threads) with one or two others, so they are longer than a run alone.

## ISPD 2005 vs SimPL

| design | ours | legal | time | SimPL | ours vs SimPL |
|---|---|---|---|---|---|
| adaptec1 | 7.190e+07 | PASS | 25.3 s | 7.687e+07 | -6.5% |
| adaptec2 | 8.070e+07 | PASS | 27.8 s | 9.037e+07 | -10.7% |
| adaptec3 | 1.881e+08 | PASS | 51.9 s | 2.064e+08 | -8.9% |
| adaptec4 | 1.707e+08 | PASS | 65.9 s | 1.860e+08 | -8.2% |
| bigblue1 | 8.908e+07 | PASS | 31.4 s | 9.585e+07 | -7.1% |
| bigblue2 | 1.343e+08 | PASS | 60.8 s | 1.436e+08 | -6.5% |
| bigblue3 | 2.965e+08 | PASS | 181.2 s | 3.362e+08 | -11.8% |
| bigblue4 | 7.358e+08 | PASS | 231.8 s | 7.968e+08 | -7.6% |

Geomean gap to SimPL: -8.4% over 8 design(s).

## ISPD 2015 vs DREAMPlace 3.0 (fenced designs)

| design | fences | ours | legal | time | Eh?Placer | NTUplace4dr | DREAMPlace 3.0 | ours vs DP3 | ours vs NTU4dr |
|---|---|---|---|---|---|---|---|---|---|
| mgc_des_perf_a | 4 | 1.639e+09 | PASS | 11.1 s | 2.690e+09 | 2.440e+09 | 2.230e+09 | -26.5% | -32.8% |
| mgc_des_perf_b | 12 | 1.311e+09 | PASS | 14.2 s | 1.770e+09 | 2.000e+09 | 1.800e+09 | -27.2% | -34.4% |
| mgc_edit_dist_a | 1 | 3.461e+09 | PASS | 11.0 s | 5.080e+09 | 4.910e+09 | 4.260e+09 | -18.8% | -29.5% |
| mgc_matrix_mult_b | 3 | 2.857e+09 | PASS | 27.3 s | 3.820e+09 | 3.640e+09 | 3.160e+09 | -9.6% | -21.5% |
| mgc_matrix_mult_c | | not in benchmark/ | | | 3.710e+09 | 3.480e+09 | 3.060e+09 | | |
| mgc_pci_bridge32_a | 4 | 3.091e+08 | PASS | 4.8 s | 4.100e+08 | 4.720e+08 | 3.880e+08 | -20.3% | -34.5% |
| mgc_pci_bridge32_b | 3 | 4.802e+08 | PASS | 5.1 s | 8.140e+08 | 6.980e+08 | 6.360e+08 | -24.5% | -31.2% |
| mgc_superblue11_a | 4 | 3.229e+10 | PASS | 137.2 s | 3.930e+10 | 4.000e+10 | 3.510e+10 | -8.0% | -19.3% |
| mgc_superblue16_a | 2 | 2.340e+10 | PASS | 105.1 s | 2.860e+10 | 2.940e+10 | 2.690e+10 | -13.0% | -20.4% |

Geomean gap to DREAMPlace 3.0: -18.8% over 8 design(s).

### Other ISPD 2015 designs (no published HPWL)

| design | ours | legal | time |
|---|---|---|---|
| mgc_des_perf_1 | 1.041e+09 | PASS | 8.8 s |
| mgc_fft_1 | 3.746e+08 | PASS | 3.6 s |
| mgc_fft_2 | 3.184e+08 | PASS | 4.1 s |
| mgc_fft_a | 5.484e+08 | PASS | 3.9 s |
| mgc_fft_b | 7.293e+08 | PASS | 2.9 s |
| mgc_matrix_mult_1 | 1.954e+09 | PASS | 21.0 s |
| mgc_matrix_mult_a | 2.779e+09 | PASS | 22.4 s |
| mgc_superblue12 | 2.104e+10 | PASS | 220.1 s |

## ICCAD04 mixed-size vs Kraftwerk2 and NTUplace3

| design | ours | legal | time | Kraftwerk2 | NTUplace3 | ours vs K2 |
|---|---|---|---|---|---|---|
| dma | 3.868e+08 | PASS | 2.9 s | – | – | – |
| dsp1 | 8.223e+08 | PASS | 4.3 s | – | – | – |
| dsp2 | 8.241e+08 | PASS | 5.0 s | – | – | – |
| ibm01 | 1.994e+06 | PASS | 2.5 s | 2.240e+06 | 2.170e+06 | -11.0% |
| ibm02 | 4.296e+06 | PASS | 2.9 s | 4.900e+06 | 4.630e+06 | -12.3% |
| ibm03 | 5.818e+06 | PASS | 3.5 s | 6.610e+06 | 6.650e+06 | -12.0% |
| ibm04 | 6.589e+06 | PASS | 3.6 s | 7.630e+06 | 7.210e+06 | -13.6% |
| ibm05 | 9.045e+06 | PASS | 3.3 s | 9.790e+06 | 9.660e+06 | -7.6% |
| ibm06 | 5.278e+06 | PASS | 3.9 s | 6.110e+06 | 5.940e+06 | -13.6% |
| ibm07 | 8.946e+06 | PASS | 8.8 s | 1.042e+07 | 9.900e+06 | -14.1% |
| ibm08 | 1.060e+07 | PASS | 9.1 s | 1.297e+07 | 1.229e+07 | -18.3% |
| ibm09 | 1.064e+07 | PASS | 11.7 s | 1.198e+07 | 1.200e+07 | -11.2% |
| ibm10 | 2.502e+07 | PASS | 13.1 s | 3.015e+07 | 2.849e+07 | -17.0% |
| ibm11 | 1.559e+07 | PASS | 12.2 s | 1.759e+07 | 1.754e+07 | -11.4% |
| ibm12 | 2.852e+07 | PASS | 12.2 s | 3.142e+07 | 3.207e+07 | -9.2% |
| ibm13 | 2.004e+07 | PASS | 14.4 s | 2.248e+07 | 2.216e+07 | -10.8% |
| ibm14 | 3.163e+07 | PASS | 32.2 s | 3.513e+07 | 3.536e+07 | -10.0% |
| ibm15 | 4.100e+07 | PASS | 35.5 s | 4.758e+07 | 4.538e+07 | -13.8% |
| ibm16 | 4.719e+07 | PASS | 37.0 s | 5.417e+07 | 5.759e+07 | -12.9% |
| ibm17 | 5.860e+07 | PASS | 39.6 s | 6.663e+07 | 6.673e+07 | -12.0% |
| ibm18 | 3.756e+07 | PASS | 49.0 s | 4.236e+07 | 4.158e+07 | -11.3% |
| risc1 | 1.161e+09 | PASS | 3.8 s | – | – | – |
| risc2 | 1.157e+09 | PASS | 3.8 s | – | – | – |

Geomean gap to Kraftwerk2: -12.4% over 18 design(s).

The I/O pads of `dma`, `dsp1`, `dsp2`, `risc1` and `risc2` have no size in their files and are read as points; results from before the pads were read are shorter and not comparable.

## Sources

- SimPL: Kim, Lee, Markov, SimPL, IEEE TCAD 2012, Table I (legal HPWL after FastPlace-DP and Capo cell flipping; flipping is not allowed by the ISPD 2005 contest)
- DREAMPlace 3.0: Gu et al., DREAMPlace 3.0, ICCAD 2020, Table 1 (legal HPWL with fence regions; Eh?Placer, NTUplace4dr and DREAMPlace 3.0). Those placers also keep the density below each design's limit for routing, which KTPlace does not, so the gap flatters KTPlace.
- Kraftwerk2, NTUplace3: Spindler, Schlichtmann, Johannes, Kraftwerk2, IEEE TCAD 2008, Table IV(a) (mixed-size designs, macros movable)
