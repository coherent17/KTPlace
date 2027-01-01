[← 1. A wirelength with a slope](01-smooth-wirelength.md) · [ePlace overview](README.md) · [3. The field from cosine waves →](03-the-field.md)

# 2. Cells as electric charges

*In the paper: §3, equations (11)–(16).
Background: [Foundations chapter 6](../../foundations/06-density-and-potentials.md).*

### 2.1 The analogy

Turn every cell and every macro $i$ into a positive charge $q_i$ equal to its area
$A_i$. Charges make a **potential** $\psi$, high where many of them sit together, and an
**electric field** $\xi$, which points downhill on the potential:

$$
\xi = -\nabla\psi = \left(-\frac{\partial\psi}{\partial x},\ -\frac{\partial\psi}{\partial y}\right) \qquad \text{(11)}
$$

Each charge then has an energy and feels a force:

$$
N_i = q_i\,\psi_i, \qquad F_i = q_i\,\xi_i
$$

Equal charges repel, so a heap of cells pushes itself apart. The paper calls this
density function **eDensity**.

| placement | electrostatics |
| --- | --- |
| cell or macro $i$ | positive charge $q_i = A_i$ |
| density $\rho$ | charge density |
| how crowded the placement is | electric energy $N$ |
| the way out of the crowd | electric force $q_i\xi_i$ |
| even density everywhere | equilibrium: no field, no energy |

### 2.2 Even density must be the resting state

With positive charges alone something goes wrong: they push each other as far apart as
possible and end up lined up along the edge of the chip. So the average density is
subtracted everywhere (the paper: the zero-frequency or *DC* component is removed).
Places that are fuller than average keep a positive charge, emptier places become
negative and attract cells. The total is zero, and when the density is the same
everywhere nothing is left: no charge, no field, no energy. That is the supply and demand
balance of [Foundations §6.1](../../foundations/06-density-and-potentials.md#61-density-demand-minus-supply).

### 2.3 The crowding cost and its slope (14)–(16)

The penalty function of [§1.5](01-smooth-wirelength.md#15-one-cost-for-both-goals-79) is
the energy of the whole system:

$$
N(v) = \frac12 \sum_{i} q_i\,\psi_i \qquad \text{(14)}
$$

The energy belongs to *pairs* of charges, and the sum counts every pair twice, hence the
$\tfrac12$. The cost to minimize is $f(v) = W(v) + \lambda N(v)$ (15), and its slope is

$$
\nabla f(v) = \nabla W(v) - \lambda\,(q_1\xi_{1x},\ q_1\xi_{1y},\ q_2\xi_{2x},\ \dots)^T \qquad \text{(16)}
$$

Why does the $\tfrac12$ disappear? Moving charge $i$ changes its own energy, and by the
same amount the energy of all the others, since each pair shares one energy. The two
halves add up to a whole $q_i\,\partial\psi/\partial x$.

**Example.** Two cells with charges 3 and 5 whose mutual potential is $g(d)$ at
distance $d$: $\psi_1 = 5\,g(d)$ and $\psi_2 = 3\,g(d)$. Then
$N = \tfrac12(3 \cdot 5g + 5 \cdot 3g) = 15\,g(d)$, one energy for the pair. Moving the
first cell away by a little changes $N$ by $15\,g'(d)$, and $q_1\,\psi_1' = 3 \cdot 5\,g'(d)$
is the same number.

This settles a question that other placers answer by experiment: where should the
spreading force point, and how strong should it be? Here both follow from the cost. The
force points where the crowding falls fastest, and its size is the cell's share in that
fall. One number, $\lambda$, balances it against the wires.

### 2.4 Fillers (13)

The energy is zero only when the density is even *everywhere*. On a chip with plenty of
free space that would scatter the cells all over it and stretch the wires. So the free
space is filled with **filler cells**: movable rectangles with area and charge but
without any wires, of total area

$$
A_{fc} = \rho_t A_{ws} - A_m \qquad \text{(13)}
$$

with $A_{ws}$ the free area (the chip without its fixed macros) and $A_m$ the area of the
movable cells. Now cells and fillers together can be even everywhere while the cells
stay close to each other. The wires pull the cells together, and the fillers, which
nothing holds, drift to the places no cell wants.

<figure class="kt-figure" markdown="span">
  [![Placement without and with fillers](images/fillers.svg)](images/fillers.svg)
  <figcaption>The same 40 cells. Both placements have an even density; on the right 120 fillers provide it.</figcaption>
</figure>

**Example.** A chip has 1000 units of free area and cells of total area 400. With target
density $\rho_t = 1$ there are $1000 - 400 = 600$ units of fillers, and the cells may be
packed tight. With $\rho_t = 0.8$ there are only $800 - 400 = 400$: everything ends up
at 80% density, which leaves room between the cells for wires.

All fillers have the same size, the average size of the movable cells after the largest
10% and the smallest 10% are set aside. At the end they are thrown away.

### 2.5 Fixed macros, odd chip shapes and density scaling

- **Fixed macros** are charges that do not move. Cells feel them and stay away.
- **Dark nodes** do the same for the parts of the grid that are not chip at all. The
  grid is a rectangle; if the placement area is not, the missing parts are filled with
  fixed charges.
- **Density scaling.** A macro is solid, so its bins have density 1. When the target is
  $\rho_t = 0.8$, a density of 1 counts as crowded and the macro repels the cells
  around it although there is nothing to repel: a ring of empty space appears, and the
  wires get longer. So the charge of every fixed object and every large macro is
  multiplied by $\rho_t$. Then a macro is exactly as dense as its surroundings should be.

Kraftwerk2 meets the same ring and calls it a halo
([its guide, §2.3](../kraftwerk2/02-density-and-potential.md#23-large-modules-and-halos-3334)).

> [!IMPORTANT]
> **Key takeaways**
>
> - A cell is a charge as large as its area; the crowding cost is the electric energy $\tfrac12\sum q_i\psi_i$.
> - The slope of that cost is the electric force $q_i\xi_i$, direction and strength included.
> - Subtracting the average density makes "even everywhere" the state of zero energy.
> - Fillers occupy the spare room, so the cells can stay close together at an even density.
> - Fixed objects are scaled to the target density so they repel nobody without reason.

### Exercises

**1.** A chip has free area 2000, movable cells of area 900 and target density 0.9. How much filler area is there? The fillers measure 2 by 5; how many are there?

<details class="success" markdown>
<summary>Answer</summary>

$A_{fc} = 0.9 \cdot 2000 - 900 = 900$, and each filler has area 10, so there are 90.

</details>

**2.** What would happen with fillers of total area $A_{ws} - A_m$ when the target density is 0.8?

<details class="success" markdown>
<summary>Answer</summary>

Cells and fillers together would have the area of all the free space, so the even state has density 1 everywhere. The cells would be packed tight instead of leaving 20% of every bin free: the target density would be ignored.

</details>

**3.** A cell and a macro with 1000 times its area stand in the same field. How do their forces compare, and what trouble does that announce?

<details class="success" markdown>
<summary>Answer</summary>

The force is $q\,\xi$, so the macro's is 1000 times larger. A downhill step would throw the macro 1000 times as far as the cell. [§4.5](04-nesterov.md#45-preconditioning-3033) fixes this.

</details>

---

[← 1. A wirelength with a slope](01-smooth-wirelength.md) · [ePlace overview](README.md) · [3. The field from cosine waves →](03-the-field.md)
