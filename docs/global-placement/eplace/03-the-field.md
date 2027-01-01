[← 2. Cells as electric charges](02-cells-as-charges.md) · [ePlace overview](README.md) · [4. Nesterov's method →](04-nesterov.md)

# 3. The field from cosine waves

*In the paper: §4, equations (17)–(25).
Background: [Foundations §6.3 and §6.4](../../foundations/06-density-and-potentials.md#63-poissons-equation-how-the-landscape-is-made).*

### 3.1 A Poisson equation with exactly one answer (17)–(20)

Density and potential are linked by Poisson's equation
$\partial^2\psi/\partial x^2 + \partial^2\psi/\partial y^2 = -\rho$. On its own it has many solutions: add a
constant, or a tilted plane, to one of them and it still holds. Three conditions leave
only one:

$$
\begin{cases}
\nabla \cdot \nabla\psi(x, y) = -\rho(x, y) \\[2pt]
\hat n \cdot \nabla\psi(x, y) = 0 \ \text{ on the edge of the region} \\[2pt]
\iint \rho = \iint \psi = 0
\end{cases} \qquad \text{(20)}
$$

- **No slope across the edge** ($\hat n$ is the direction pointing outward). The force on
  a cell fades to nothing as it nears the edge of the chip, so no cell is pushed out.
- **Density adds up to zero**: the average was removed in
  [§2.2](02-cells-as-charges.md#22-even-density-must-be-the-resting-state). Without it the
  first two conditions contradict each other
  ([Foundations §6, exercise 2](../../foundations/06-density-and-potentials.md#exercises)).
- **The potential adds up to zero**: this fixes the constant.

### 3.2 Four transforms (21)–(24)

[Foundations §6.4](../../foundations/06-density-and-potentials.md#64-solving-it-on-a-grid-with-cosine-waves)
solves the equation wave by wave. In the paper's notation, for an $m \times m$ grid:

1. Write the density as a sum of cosine waves. The amount of each wave is

    $$
    a_{u,v} = \frac{1}{m}\sum_{x=0}^{m-1}\sum_{y=0}^{m-1} \rho(x, y)\cos(w_u x)\cos(w_v y) \qquad \text{(21)}
    $$

2. Divide every amount by $w_u^2 + w_v^2$ and add the waves up: that is the potential (23).
3. For the field, differentiate. The derivative of a cosine is a sine with the frequency
   in front, so

    $$
    \xi_x = \sum_{u,v} \frac{a_{u,v}\,w_u}{w_u^2 + w_v^2}\,\sin(w_u x)\cos(w_v y), \qquad
    \xi_y = \sum_{u,v} \frac{a_{u,v}\,w_v}{w_u^2 + w_v^2}\,\cos(w_u x)\sin(w_v y) \qquad \text{(24)}
    $$

The wave $u = v = 0$ is the average density. It was removed, so it is skipped and nothing
is divided by zero. A sine is 0 at both ends of the chip: the edge condition holds by
itself.

> [!NOTE]
> The cosines come from mirroring the density at the edge of the chip and repeating the
> result forever. One period is then $2m$ bins long, so wave number $u$ has the frequency
> $2\pi u / (2m) = \pi u / m$, as in the Foundations. (The paper prints $2\pi u / m$.)

### 3.3 What it costs

Each of these sums over waves is a **discrete cosine or sine transform**. Added up
directly, a 2-D transform needs about $2m^3$ multiplications. The **fast Fourier
transform** (FFT) reuses intermediate sums and needs about $m^2 \log_2 m^2$. For
$m = 1024$ that is 21 million instead of 2 billion.

Per step, ePlace

- clears the grid: $O(m^2)$,
- adds the area of every cell and filler to the bins it touches: $O(n')$ for $n'$ of them,
- calls the FFT library four times, once for (21), once for (23) and twice for (24): $O(m^2 \log m)$.

With about as many bins as cells this is $O(n \log n)$. And it is **global**: one
transform mixes all bins, so a cell immediately feels free space at the other end of the
chip. A bell-shaped density, in comparison, only knows its neighbourhood, and widening
the bell to the whole chip would cost $O(n^2)$.

### 3.4 Cells smaller than a bin (25)

The grid has a blind spot. A small cell that moves inside one bin changes nothing in any
bin's density, so the cost is flat there and its slope says nothing. The remedy is to
**stretch** a cell that is narrower than a bin to the width of a bin and to lower its
density by the same factor, so its charge stays the same:

- if $w_i < w_b$: width $w_b$, density $w_i / w_b$;
- if $w_i \ge w_b$: nothing changes.

The same is done vertically.

<figure class="kt-figure" markdown="span">
  [![Stretching a cell to one bin](images/local-smoothing.svg)](images/local-smoothing.svg)
  <figcaption>Above: a cell of width 4 inside a bin of width 10 can move without any bin noticing. Below: stretched, it covers parts of two bins, and every move shifts its share.</figcaption>
</figure>

Unless a stretched cell stands exactly in the middle of a bin, it touches two
neighbouring bins, and each of them gets

$$
\tilde l_x(i, b) = \left(1 - \frac{|c_i - c_b|}{w_b}\right) w_i \qquad \text{(25)}
$$

of its width, with $c_i$ and $c_b$ the centres of the cell and the bin. Move the cell to the right and the
right bin gains exactly what the left one loses. The density cost now reacts to the
smallest movement.

**Example.** $w_b = 10$, $w_i = 4$, and the cell's centre is 3 to the right of the centre
of bin $b$. Bin $b$ gets $(1 - 3/10) \cdot 4 = 2.8$ and the bin to its right
$(1 - 7/10) \cdot 4 = 1.2$. Together: 4, the width of the cell.

### 3.5 Does it converge?

Packing cells of many sizes is NP-hard, so nobody can promise a perfect end state. For
cells of equal size the paper argues as follows. If the density is not even, some
$a_{u,v}$ in (21) is not zero. Then some term of the field (24) is not zero either, so
there is a force, and following it lowers the energy. The movement can only stop when the
density is even everywhere.

> [!IMPORTANT]
> **Key takeaways**
>
> - Three conditions (no slope across the edge, zero total charge, zero total potential) make the solution unique.
> - Cosine waves turn Poisson's equation into one division per wave; sines give the field directly.
> - The FFT does it in $O(m^2 \log m)$, and the force is global from the first step.
> - Cells narrower than a bin are stretched to one bin with the same charge, so that no move goes unnoticed.

### Exercises

**1.** The density on a chip of $8 \times 8$ bins has a single wave, $u = 1$, $v = 0$, with $a_{1,0} = 1$. What are the largest values of the potential and of $\xi_x$?

<details class="success" markdown>
<summary>Answer</summary>

$w_1 = \pi/8 \approx 0.393$. The potential's wave has the amount $1/w_1^2 \approx 6.48$, the field's $w_1/w_1^2 = 1/w_1 \approx 2.55$. A density that is off by only 1 over long distances makes a strong field.

</details>

**2.** The same with $u = 4$. What does that say about fine patterns?

<details class="success" markdown>
<summary>Answer</summary>

$w_4 = \pi/2 \approx 1.571$: potential $0.41$, field $0.64$. The same unevenness in a pattern four times as fine makes a field four times as weak: large-scale crowding is resolved first, details later.

</details>

**3.** A cell of width 6 stands exactly in the middle of a bin of width 10. Which bins does it count for after stretching?

<details class="success" markdown>
<summary>Answer</summary>

Only its own: $|c_i - c_b| = 0$, so that bin gets all 6 and the neighbours, at distance 10, get $(1 - 10/10) \cdot 6 = 0$. It starts to count for a neighbour with the first move in its direction.

</details>

---

[← 2. Cells as electric charges](02-cells-as-charges.md) · [ePlace overview](README.md) · [4. Nesterov's method →](04-nesterov.md)
