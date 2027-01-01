[← 3. The field from cosine waves](03-the-field.md) · [ePlace overview](README.md) · [5. The loop and the results →](05-the-loop-and-results.md)

# 4. Nesterov's method

*In the paper: §5, equations (26)–(33).
Background: [Foundations chapter 4](../../foundations/04-solving-linear-systems.md), §4.3 to §4.5.*

### 4.1 Downhill, and what holds it back

The cost $f = W + \lambda N$ and its slope are known everywhere. The simplest walk takes
a step against the slope and repeats: $v_{k+1} = v_k - \alpha \nabla f(v_k)$. In a long,
narrow valley it is slow: the steps that are safe for the steep sides are tiny along the
flat floor ([Foundations §4.3](../../foundations/04-solving-linear-systems.md#43-downhill-and-why-plain-downhill-zigzags)).

Earlier nonlinear placers use **conjugate gradients** with a **line search**: choose a
direction, then try several step lengths along it and keep the best. Each try evaluates
the whole cost again. In the paper's profile of adaptec1 the line search takes about 63%
of the global placement time. Conjugate gradients also lose their advantage here, because
the cost is far from the quadratic bowl they are made for.

### 4.2 Momentum (Algorithm 2)

Nesterov's method (1983) keeps two points: the solution $u_k$ and a **reference point**
$v_k$ a little ahead of it. The slope is taken at the reference point:

$$
\begin{aligned}
u_{k+1} &= v_k - \alpha_k \nabla f(v_k) \\
a_{k+1} &= \left(1 + \sqrt{4a_k^2 + 1}\right) / 2 \\
v_{k+1} &= u_{k+1} + \frac{a_k - 1}{a_{k+1}}\,(u_{k+1} - u_k)
\end{aligned}
$$

starting with $a_0 = 1$ and $u_0 = v_0$. The last line is the trick: after every step, go
on a bit in the direction of the last move, like a ball that keeps its speed. How much is
set by the sequence $a_k$ alone:

| $k$ | 0 | 1 | 2 | 3 | 4 | 5 | 6 | 7 |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| $a_k$ | 1 | 1.618 | 2.194 | 2.750 | 3.295 | 3.833 | 4.365 | 4.894 |
| $(a_k - 1)/a_{k+1}$ | 0 | 0.28 | 0.43 | 0.53 | 0.60 | 0.65 | 0.69 | 0.72 |

The share climbs towards 1: the longer the walk has gone the same way, the faster it
moves.

<figure class="kt-figure" markdown="span">
  [![Plain descent and Nesterov's method](images/nesterov.svg)](images/nesterov.svg)
  <figcaption>The cost ½(x² + 25y²) from the same start with the same step length. Nesterov's method may run past the minimum and come back; it is still far ahead.</figcaption>
</figure>

For a convex cost, plain descent leaves an error that shrinks like $1/k$ with the number
of steps $k$. Nesterov's method reaches $1/k^2$ (27), and no method that looks only at
slopes can promise better. Placement is not convex, since the energy has many valleys, so
the theorem does not apply here; the speed turns out to carry over.

### 4.3 How long a step? (26), (28)

A step is safe when the slope does not change much on the way. That is what the
**Lipschitz constant** $L$ of the slope measures: the most the slope can change per unit
of distance,

$$
\|\nabla f(u) - \nabla f(v)\| \le L\,\|u - v\| \qquad \text{(28)}
$$

With $\alpha = 1/L$ every step lowers the cost by at least
$\tfrac12 \alpha \|\nabla f\|^2$ (26), which is what the $1/k^2$ rate needs.

**Example.** $f(x) = \tfrac12 c x^2$ has the slope $cx$, which changes by $c$ per unit:
$L = c$. The step $1/c$ leads from any $x$ to $x - \tfrac1c \cdot cx = 0$, the minimum, in
one go. A steep valley (large $c$) asks for short steps, a flat one allows long ones.

### 4.4 The step for free (29)

Nobody knows $L$ for a placement, and it changes all the time: $\gamma$ shrinks and
$\lambda$ grows. ePlace estimates it from the last two reference points, whose slopes
are known anyway:

$$
\tilde L_k = \frac{\|\nabla f(v_k) - \nabla f(v_{k-1})\|}{\|v_k - v_{k-1}\|}, \qquad \alpha_k = \frac{1}{\tilde L_k} \qquad \text{(29)}
$$

This needs no extra evaluation of the cost. And because $v_k$ and $v_{k-1}$ are close to each
other, the estimate describes the landscape right here; two points far apart could
miss a steep place between them and make the step too long.

**Example.** From one step to the next the placement moves by a distance of 20 and the
slope changes by 4. Then $\tilde L = 4/20 = 0.2$ and the step is $\alpha = 5$.

### 4.5 Preconditioning (30)–(33)

The slope of a cell is the sum of its wires' pulls plus $\lambda$ times charge times
field. A macro with 10,000 times the area of a cell feels 10,000 times the push, and a
single step length cannot suit both: what moves the cell sensibly throws the macro from
one edge of the chip to the other. In the paper bigblue3, a design with movable macros,
does not converge at all without the following fix.

Divide each cell's slope by an estimate of how fast that slope changes, the second
derivative of the cost in this cell's own coordinate. Exact values would be expensive, so
the paper takes the simplest stand-ins:

- for the wirelength, the number of nets on the cell, $|E_i|$ (31),
- for the energy, its charge, $q_i$ (32).

$$
\text{step direction of cell } i:\quad \frac{\nabla_i f}{|E_i| + \lambda q_i} \qquad \text{(33)}
$$

It is the [Jacobi preconditioner](../../foundations/04-solving-linear-systems.md#45-condition-number-and-preconditioning)
of linear systems, applied to a nonlinear one: the long valley becomes rounder.

**Example.** $\lambda = 0.1$ and a field of strength 1. A cell with 3 nets and area 1 has
a push of 0.1; a macro with 50 nets and area 10,000 has 1000.

| | push $\lambda q \xi$ | $\lvert E\rvert + \lambda q$ | after dividing |
| --- | ---: | ---: | ---: |
| cell | 0.1 | 3.1 | 0.032 |
| macro | 1000 | 1050 | 0.95 |

The macro still moves faster, but 30 times instead of 10,000 times.

### 4.6 What each part brings

On the ISPD 2005 designs the paper measures, on average:

- Nesterov's method with the predicted step instead of conjugate gradients with line
  search: **2.28% shorter** wirelength and **2.21 times faster**;
- preconditioning on top: another **2.42% shorter**, at about the same run time.

> [!IMPORTANT]
> **Key takeaways**
>
> - Nesterov's method takes the slope at a point ahead of the solution and keeps its momentum; the error shrinks like $1/k^2$ instead of $1/k$.
> - The right step is $1/L$, and $L$ is estimated from the last two slopes at no cost, so there is no line search.
> - Dividing a cell's slope by $|E_i| + \lambda q_i$ makes one step length fit cells and macros.

### Exercises

**1.** At which step does the momentum share $(a_k - 1)/a_{k+1}$ first exceed one half?

<details class="success" markdown>
<summary>Answer</summary>

At $k = 3$: $(2.750 - 1)/3.295 \approx 0.53$.

</details>

**2.** The cost is $\tfrac12(x^2 + 25y^2)$. What are $L$ and the step length, and what does one step do to the point $(10, 2)$?

<details class="success" markdown>
<summary>Answer</summary>

The slope is $(x, 25y)$; it changes fastest in $y$, so $L = 25$ and $\alpha = 1/25$. One step leads to $(10 - 10/25,\ 2 - 50/25) = (9.6, 0)$: $y$ is finished at once, $x$ has hardly started. This is the figure above.

</details>

**3.** What would preconditioning do to that cost?

<details class="success" markdown>
<summary>Answer</summary>

Divide each slope by its own second derivative, 1 and 25: the direction becomes $(x, y)$, and with step length 1 a single step reaches the minimum. The valley has become a round bowl.

</details>

---

[← 3. The field from cosine waves](03-the-field.md) · [ePlace overview](README.md) · [5. The loop and the results →](05-the-loop-and-results.md)
