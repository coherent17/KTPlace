# KTPlace benchmark status

Generated 2027-01-01 15:40 CST at commit 7d87d95 SimPL: a region takes its pieces out of its bins and puts them back.

HPWL is after detailed placement; *legal* is the verdict of ktplace's independent placement check.

Times are from runs that shared the machine (16 threads) with one or two others, so they are longer than a run alone.

## ISPD 2005 vs SimPL

| design | ours | legal | time | SimPL | ours vs SimPL |
|---|---|---|---|---|---|
| adaptec1 | 7.623e+07 | PASS | 35.8 s | 7.687e+07 | -0.8% |
| adaptec2 | 8.695e+07 | PASS | 31.9 s | 9.037e+07 | -3.8% |
| adaptec3 | 2.025e+08 | PASS | 60.5 s | 2.064e+08 | -1.9% |
| adaptec4 | 1.797e+08 | PASS | 55.7 s | 1.860e+08 | -3.4% |
| bigblue1 | 9.523e+07 | PASS | 79.2 s | 9.585e+07 | -0.6% |
| bigblue2 | 1.413e+08 | PASS | 55.5 s | 1.436e+08 | -1.6% |
| bigblue3 | 3.178e+08 | PASS | 172.5 s | 3.362e+08 | -5.5% |
| bigblue4 | 7.812e+08 | PASS | 231.8 s | 7.968e+08 | -2.0% |

Geomean gap to SimPL: -2.5% over 8 design(s).

## ISPD 2015 vs DREAMPlace 3.0 (fenced designs)

| design | fences | ours | legal | time | Eh?Placer | NTUplace4dr | DREAMPlace 3.0 | ours vs DP3 | ours vs NTU4dr |
|---|---|---|---|---|---|---|---|---|---|
| mgc_des_perf_a | 4 | 1.900e+09 | PASS | 12.6 s | 2.690e+09 | 2.440e+09 | 2.230e+09 | -14.8% | -22.1% |
| mgc_des_perf_b | 12 | 1.650e+09 | PASS | 14.7 s | 1.770e+09 | 2.000e+09 | 1.800e+09 | -8.4% | -17.5% |
| mgc_edit_dist_a | 1 | 3.730e+09 | PASS | 12.6 s | 5.080e+09 | 4.910e+09 | 4.260e+09 | -12.4% | -24.0% |
| mgc_matrix_mult_b | 3 | 3.157e+09 | PASS | 9.5 s | 3.820e+09 | 3.640e+09 | 3.160e+09 | -0.1% | -13.3% |
| mgc_matrix_mult_c | | not in benchmark/ | | | 3.710e+09 | 3.480e+09 | 3.060e+09 | | |
| mgc_pci_bridge32_a | 4 | 3.673e+08 | PASS | 2.3 s | 4.100e+08 | 4.720e+08 | 3.880e+08 | -5.3% | -22.2% |
| mgc_pci_bridge32_b | 3 | 5.158e+08 | PASS | 1.3 s | 8.140e+08 | 6.980e+08 | 6.360e+08 | -18.9% | -26.1% |
| mgc_superblue11_a | 4 | 3.639e+10 | PASS | 136.2 s | 3.930e+10 | 4.000e+10 | 3.510e+10 | +3.7% | -9.0% |
| mgc_superblue16_a | 2 | 2.475e+10 | PASS | 71.2 s | 2.860e+10 | 2.940e+10 | 2.690e+10 | -8.0% | -15.8% |

Geomean gap to DREAMPlace 3.0: -8.3% over 8 design(s).

### Other ISPD 2015 designs (no published HPWL)

| design | ours | legal | time |
|---|---|---|---|
| mgc_des_perf_1 | 1.165e+09 | PASS | 16.8 s |
| mgc_fft_1 | 3.914e+08 | PASS | 6.0 s |
| mgc_fft_2 | 3.311e+08 | PASS | 2.1 s |
| mgc_fft_a | 5.610e+08 | PASS | 1.5 s |
| mgc_fft_b | 7.500e+08 | PASS | 3.0 s |
| mgc_matrix_mult_1 | 2.088e+09 | PASS | 29.4 s |
| mgc_matrix_mult_a | 2.973e+09 | PASS | 9.6 s |
| mgc_superblue12 | 2.530e+10 | PASS | 208.6 s |

## ICCAD04 mixed-size vs Kraftwerk2 and NTUplace3

| design | ours | legal | time | Kraftwerk2 | NTUplace3 | ours vs K2 |
|---|---|---|---|---|---|---|
| dma | 4.207e+08 | PASS | 6.8 s | – | – | – |
| dsp1 | 1.000e+09 | PASS | 13.1 s | – | – | – |
| dsp2 | 9.244e+08 | PASS | 6.8 s | – | – | – |
| ibm01 | 2.358e+06 | PASS | 1.7 s | 2.240e+06 | 2.170e+06 | +5.3% |
| ibm02 | 5.060e+06 | PASS | 8.2 s | 4.900e+06 | 4.630e+06 | +3.3% |
| ibm03 | 6.628e+06 | PASS | 10.0 s | 6.610e+06 | 6.650e+06 | +0.3% |
| ibm04 | 7.725e+06 | PASS | 5.5 s | 7.630e+06 | 7.210e+06 | +1.2% |
| ibm05 | 9.617e+06 | PASS | 4.2 s | 9.790e+06 | 9.660e+06 | -1.8% |
| ibm06 | 5.878e+06 | PASS | 6.8 s | 6.110e+06 | 5.940e+06 | -3.8% |
| ibm07 | 1.024e+07 | PASS | 9.9 s | 1.042e+07 | 9.900e+06 | -1.8% |
| ibm08 | 1.237e+07 | PASS | 9.5 s | 1.297e+07 | 1.229e+07 | -4.6% |
| ibm09 | 1.184e+07 | PASS | 9.0 s | 1.198e+07 | 1.200e+07 | -1.1% |
| ibm10 | 2.901e+07 | PASS | 14.4 s | 3.015e+07 | 2.849e+07 | -3.8% |
| ibm11 | 1.835e+07 | PASS | 24.2 s | 1.759e+07 | 1.754e+07 | +4.3% |
| ibm12 | 3.284e+07 | PASS | 29.6 s | 3.142e+07 | 3.207e+07 | +4.5% |
| ibm13 | 2.228e+07 | PASS | 17.5 s | 2.248e+07 | 2.216e+07 | -0.9% |
| ibm14 | 3.479e+07 | PASS | 30.3 s | 3.513e+07 | 3.536e+07 | -1.0% |
| ibm15 | 4.621e+07 | PASS | 39.5 s | 4.758e+07 | 4.538e+07 | -2.9% |
| ibm16 | 5.517e+07 | PASS | 46.9 s | 5.417e+07 | 5.759e+07 | +1.9% |
| ibm17 | 6.587e+07 | PASS | 44.5 s | 6.663e+07 | 6.673e+07 | -1.1% |
| ibm18 | 4.146e+07 | PASS | 42.0 s | 4.236e+07 | 4.158e+07 | -2.1% |
| risc1 | 1.538e+09 | PASS | 7.2 s | – | – | – |
| risc2 | 1.377e+09 | PASS | 6.7 s | – | – | – |

Geomean gap to Kraftwerk2: -0.3% over 18 design(s).

The I/O pads of `dma`, `dsp1`, `dsp2`, `risc1` and `risc2` have no size in their files and are read as points; results from before the pads were read are shorter and not comparable.

## Sources

- SimPL: Kim, Lee, Markov, SimPL, IEEE TCAD 2012, Table I (legal HPWL after FastPlace-DP and Capo cell flipping; flipping is not allowed by the ISPD 2005 contest)
- DREAMPlace 3.0: Gu et al., DREAMPlace 3.0, ICCAD 2020, Table 1 (legal HPWL with fence regions; Eh?Placer, NTUplace4dr and DREAMPlace 3.0). Those placers also keep the density below each design's limit for routing, which KTPlace does not, so the gap flatters KTPlace.
- Kraftwerk2, NTUplace3: Spindler, Schlichtmann, Johannes, Kraftwerk2, IEEE TCAD 2008, Table IV(a) (mixed-size designs, macros movable)
