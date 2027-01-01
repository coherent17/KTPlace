[← 4. Nesterov's method](04-nesterov.md) · [ePlace overview](README.md)

# 5. The loop and the results

*In the paper: §6 and §7, equations (34)–(38), Algorithm 3.*

### 5.1 The flow

```mermaid
flowchart TB
    ip["minimal quadratic wirelength<br/>(Bound2Bound springs)"]:::stage --> init["scatter the fillers,<br/>set λ₀ and γ"]:::stage
    init --> rho["density of cells, fillers,<br/>macros and dark nodes"]:::simpl
    subgraph loop["global placement, at most 3000 steps"]
        rho --> field["field by FFT"]:::simpl
        field --> slope["slope: wires + λ · charge · field,<br/>preconditioned"]:::simpl
        slope --> step["Nesterov step, length 1/L̃"]:::simpl
        step --> upd["new overflow τ, λ and γ"]:::simpl
        upd -- "τ > 10%" --> rho
    end
    upd -- "τ ≤ 10%" --> out["drop the fillers;<br/>legalization, detailed placement"]:::stage
    classDef stage fill:#ccfbf1,stroke:#0f766e,color:#042f2e
    classDef simpl fill:#fce7f3,stroke:#db2777,color:#500724
```

There is no clustering. Earlier nonlinear placers first merge the cells into some
thousand clusters, place those, and open them up level by level, because a flat netlist
was too slow for them. Merging decisions made that early cost wirelength. ePlace always
works on all cells, and on a grid that is fine from the first step to the last.

### 5.2 The grid

The FFT needs a power of two. The paper takes the smallest power of two that is at least
$\sqrt{n'}$, for $n'$ cells and fillers together, so there is about one bin per object,
and never more than $m = 1024$. With a coarser grid several cells share one
bin and one force; they stick together and move as a lump.

**Example.** 200,000 cells and 150,000 fillers: $\sqrt{350{,}000} \approx 592$, so
$m = 1024$. With 100,000 objects $\sqrt{n'} \approx 316$ and $m = 512$.

### 5.3 The penalty factor (35), (36)

At the start, $\lambda_0$ makes both sides equally strong: the sum of all wire pulls
divided by the sum of all electric pushes,

$$
\lambda_0 = \frac{\sum_i \left(|\partial W/\partial x_i| + |\partial W/\partial y_i|\right)}{\sum_i q_i\left(|\xi_{ix}| + |\xi_{iy}|\right)} \qquad \text{(35)}
$$

After every step it is multiplied by a factor that depends on how much the wirelength
grew in that step:

$$
\lambda_k = \mu_k \lambda_{k-1}, \qquad \mu_k = 1.1^{\,1 - \Delta\text{HPWL}_k / \Delta\text{HPWL}_\text{ref}} \qquad \text{(36)}
$$

kept between 0.75 and 1.1, with $\Delta\text{HPWL}_\text{ref} = 3.5 \cdot 10^5$. So
$\lambda$ rises as long as spreading is cheap, and eases off when the wirelength jumps.

| wirelength change in this step | factor $\mu_k$ |
| ---: | ---: |
| falls or stays the same | 1.1 |
| $+1.75 \cdot 10^5$ (half the reference) | 1.049 |
| $+3.5 \cdot 10^5$ (the reference) | 1 |
| $+10.5 \cdot 10^5$ (three times) | 0.826 |
| $+20 \cdot 10^5$ | 0.75 (the lower limit) |

### 5.4 Sharpening the wirelength (38)

Progress is measured by the **density overflow** $\tau$, the share of the movable area
that lies above the target in its bin:

$$
\tau = \frac{\sum_b \max(\rho'_b - \rho_t,\ 0)\,A_b}{\sum_i A_i} \qquad \text{(37)}
$$

Here $\rho'_b$ counts movable cells only, no fillers. It starts near 100% and the loop
stops at 10%. The same number controls the smoothness of the wirelength
([§1.3](01-smooth-wirelength.md#13-the-weighted-average-6)):

$$
\gamma(\tau) = 8\,w_b \cdot 10^{\,k\tau + b}, \qquad k = \tfrac{20}{9},\ b = -\tfrac{11}{9} \qquad \text{(38)}
$$

| overflow $\tau$ | 100% | 80% | 50% | 30% | 20% | 10% |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| $\gamma$ in bin widths | 80 | 28.8 | 6.2 | 2.2 | 1.3 | 0.8 |

Early on, every pin of a net is pulled over long distances, and cells travel far. Near
the end only the outermost pins are pulled, and only cells that can move without making a
net longer still give way.

### 5.5 Results on ISPD 2005

Wirelength in millions after legalization and detailed placement (paper Table II), next to
the best quadratic and nonlinear placers of the time. Lower is better.

| design | ePlace | BonnPlace | POLAR | mPL6 | NTUplace3 |
| --- | ---: | ---: | ---: | ---: | ---: |
| adaptec1 | **74.63** | 76.87 | 77.21 | 77.93 | 80.29 |
| adaptec2 | **84.84** | 86.36 | 86.16 | 92.04 | 90.18 |
| adaptec3 | **194.57** | 202.00 | 201.30 | 214.16 | 233.77 |
| adaptec4 | **179.02** | 181.53 | 182.37 | 193.89 | 215.02 |
| bigblue1 | **90.99** | 94.85 | 94.67 | 96.80 | 98.65 |
| bigblue2 | **141.83** | 144.21 | 143.85 | 152.34 | 158.27 |
| bigblue3 | **308.77** | 317.17 | 324.53 | 344.25 | 346.33 |
| bigblue4 | **753.20** | 781.79 | 781.06 | 829.44 | 829.09 |
| others on average | | +2.83% | +3.08% | +8.33% | +12.05% |

The same settings are used for every design. On ISPD 2006, where exceeding a given density
is penalized, ePlace has the best score on seven of the eight designs and is 4.59% ahead
of MAPLE, the best placer before it.

### 5.6 Run time

On one thread, adaptec1 takes 4.3 minutes and bigblue4 with 2.2 million cells 64
minutes. Relative to ePlace, on average over ISPD 2005:

| placer | kind | run time |
| --- | --- | ---: |
| FastPlace3, ComPLx | quadratic | 0.5× |
| RQL | quadratic | 0.9× |
| **ePlace** | nonlinear | **1×** |
| NTUplace3 | nonlinear, clustered | 1.4× |
| mPL6 | nonlinear, clustered | 3.8× |
| APlace3 | nonlinear, clustered | 9.1× |

So it is the fastest of the nonlinear placers without any clustering, but the fastest
quadratic ones need half the time. In global placement, 60% of the work is the density and its slope and 20% the
wirelength slope. Both are the same small computation repeated for every bin or net, and
the paper closes by pointing to GPUs as the next step.

> [!IMPORTANT]
> **Key takeaways**
>
> - ePlace places the flat netlist on one fine grid, with no clustering.
> - $\lambda$ starts where pull and push are equal and grows by up to 10% per step, less when the wirelength jumps.
> - $\gamma$ shrinks with the overflow, from 80 bin widths to less than one; the loop stops at 10% overflow.
> - On every ISPD 2005 design it has the shortest wirelength of the eleven placers compared; only the fastest quadratic placers need less time.

### Exercises

**1.** A design has 1.1 million cells and 500,000 fillers. Which grid does ePlace use?

<details class="success" markdown>
<summary>Answer</summary>

$\sqrt{1.6 \cdot 10^6} \approx 1265$; the next power of two is 2048, but the limit is 1024. So $1024 \times 1024$, about one and a half objects per bin.

</details>

**2.** The wirelength grows by $7 \cdot 10^5$ in one step. What happens to $\lambda$?

<details class="success" markdown>
<summary>Answer</summary>

$\mu = 1.1^{1 - 2} = 1/1.1 \approx 0.909$: $\lambda$ falls by 9%, and the wires get time to recover.

</details>

**3.** At which overflow is $\gamma$ exactly 8 bin widths?

<details class="success" markdown>
<summary>Answer</summary>

When the exponent is 0: $\tau = -b/k = \tfrac{11}{9} / \tfrac{20}{9} = 0.55$, at 55%.

</details>

---

[← 4. Nesterov's method](04-nesterov.md) · [ePlace overview](README.md)
