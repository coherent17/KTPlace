[ePlace overview](README.md) · [2. Cells as electric charges →](02-cells-as-charges.md)

# 1. A wirelength with a slope

*In the paper: §2, equations (1)–(10).
Background: [Foundations chapter 1](../../foundations/01-placement-problem.md) and
[§2.5](../../foundations/02-math-toolkit.md#25-derivatives-with-many-variables).*

### 1.1 The problem, with a grid (3)–(4)

The chip is cut into $m \times m$ equal bins. A placement $v = (x, y)$ gives every bin
$b$ a density $\rho_b(v)$: the cell area that lies in it, as a share of the bin. Global
placement asks for

$$
\min_v\ \text{HPWL}(v) \quad\text{such that}\quad \rho_b(v) \le \rho_t \text{ for every bin } b \qquad \text{(4)}
$$

where $\rho_t$ is the **target density**. The cells may still overlap a little; they only
have to be spread well enough for a legalizer to finish the job.

Quadratic placers ([SimPL](../simpl/README.md), [Kraftwerk2](../kraftwerk2/README.md))
replace HPWL by springs, because springs lead to linear equations. ePlace is a
**nonlinear** placer: it keeps a cost that looks like HPWL and walks down its slope step
by step. For that the cost needs a slope everywhere.

### 1.2 Where HPWL has no slope

Take one net on a line with two pins at 0 and 10, and move its third pin. Between the
two others it changes nothing: HPWL stays at 10 and the slope is 0. Outside, every unit
adds a unit: the slope is $\pm 1$. At 0 and at 10 the slope jumps. These corners are
where a downhill method gets stuck or jumps back and forth, and a good placement has
pins exactly there.

<figure class="kt-figure" markdown="span">
  [![Wirelength of a three-pin net](images/smooth-wirelength.svg)](images/smooth-wirelength.svg)
  <figcaption>The length of a net with pins at 0 and 10 while a third pin moves: HPWL (dark) and the smooth version of §1.3 with two settings.</figcaption>
</figure>

### 1.3 The weighted average (6)

HPWL needs the largest and the smallest coordinate of a net. Replace the maximum by an
average that counts large coordinates much more than small ones, each pin with weight
$e^{x_i/\gamma}$, and the minimum by one with weights $e^{-x_i/\gamma}$:

$$
W_e(v) = \frac{\sum_{i \in e} x_i\, e^{x_i/\gamma}}{\sum_{i \in e} e^{x_i/\gamma}}
       - \frac{\sum_{i \in e} x_i\, e^{-x_i/\gamma}}{\sum_{i \in e} e^{-x_i/\gamma}} \qquad \text{(6)}
$$

plus the same for $y$. This is the **weighted-average** (WA) model of Hsu, Chang and
Balabanov. The length $\gamma$ sets how sharp it is: a pin that lies $\gamma$ behind the
outermost one counts $e^{-1} \approx 0.37$ times as much, one that lies $5\gamma$ behind
hardly counts.

**Example.** A net with pins at 0, 4 and 10, so HPWL = 10.

| $\gamma$ | soft maximum | soft minimum | $W_e$ |
| ---: | ---: | ---: | ---: |
| 0.5 | 10.000 | 0.001 | 9.999 |
| 1 | 9.985 | 0.072 | 9.912 |
| 2 | 9.653 | 0.533 | 9.120 |
| 5 | 7.800 | 1.988 | 5.812 |

A small $\gamma$ is accurate, a large one is smooth. Earlier placers used the
**log-sum-exp** model (5) for the same purpose; the paper picks WA because its worst
error is about half as large.

### 1.4 The slope is a pull on every pin

The derivative of $W_e$ says how each pin is pulled. For the net above:

| $\gamma$ | pin at 0 | pin at 4 | pin at 10 |
| ---: | ---: | ---: | ---: |
| 0.5 | −1.00 | 0.00 | 1.00 |
| 5 | −0.93 | −0.12 | 1.05 |

(Downhill is the opposite sign: the pin at 0 is pulled to the right, the pin at 10 to
the left.) With a small $\gamma$ only the two outermost pins feel the net, just as with
HPWL. With a large $\gamma$ the pins in between feel it too, which helps while the
placement is still far from good. ePlace starts with a large $\gamma$ and shrinks it
([§5.4](05-the-loop-and-results.md#54-sharpening-the-wirelength-38)).

### 1.5 One cost for both goals (7)–(9)

Problem (4) has one density constraint per bin, easily a million. A **penalty function**
$N(v)$ rolls them into one number that is 0 exactly when every bin keeps to its target,
and a **penalty factor** $\lambda$ adds it to the wirelength:

$$
\min_v\ f(v) = W(v) + \lambda N(v) \qquad \text{(9)}
$$

Now there is nothing left but one smooth function to walk down. With a small $\lambda$
the wires win and the cells sit in a heap; raising $\lambda$ step by step spreads them.
Every nonlinear placer works like this. What sets them apart is $N$: NTUplace3 and
APlace sum up squared excess densities, smoothed with a bell-shaped curve around each
bin (8), so a cell notices only the crowding right next to it. ePlace's $N$ is the
subject of the next chapter.

> [!IMPORTANT]
> **Key takeaways**
>
> - Nonlinear placement walks down the slope of a cost, so the cost must be smooth; HPWL has corners.
> - The weighted average replaces maximum and minimum by averages weighted with $e^{\pm x/\gamma}$; small $\gamma$ is accurate, large $\gamma$ smooth.
> - A million density constraints become one penalty $N(v)$, and $f = W + \lambda N$ with a growing $\lambda$.

### Exercises

**1.** A net has two pins, at 0 and at 6, and $\gamma = 2$. What is its weighted-average length?

<details class="success" markdown>
<summary>Answer</summary>

The far pin counts $e^{-6/2} = e^{-3} \approx 0.0498$ times the near one. Soft maximum: $(6 + 0 \cdot 0.0498)/1.0498 \approx 5.715$. Soft minimum: $(0 + 6 \cdot 0.0498)/1.0498 \approx 0.285$. So $W_e \approx 5.43$, a little less than HPWL = 6.

</details>

**2.** Why not simply choose a tiny $\gamma$ from the start?

<details class="success" markdown>
<summary>Answer</summary>

Then $W$ is nearly HPWL, corners included: only the outermost pins of a net are pulled, the slope jumps when another pin becomes the outermost one, and the walk needs tiny steps. (The exponentials also overflow: the paper notes that $\gamma$ cannot be made arbitrarily small because of the precision of the numbers.)

</details>

---

[ePlace overview](README.md) · [2. Cells as electric charges →](02-cells-as-charges.md)
