# KTPlace documentation

KTPlace places the cells of a chip design in three stages. These guides explain the algorithm behind each
stage from the ground up. They assume basic calculus, and nothing about linear algebra or chip design.

```mermaid
flowchart LR
    read[read design]:::io --> gp["global placement<br/>ePlace, SimPL, Kraftwerk2 or NTUplace"]:::stage
    gp --> lg["legalization<br/>Abacus, Tetris or RippleLG"]:::stage
    lg --> dp["detailed placement<br/>FastDP"]:::stage
    dp --> out[placed.pl]:::io
    classDef io fill:#fef3c7,stroke:#d97706,color:#451a03
    classDef stage fill:#ccfbf1,stroke:#0f766e,color:#042f2e
    classDef found fill:#e0e7ff,stroke:#4f46e5,color:#1e1b4b
    classDef simpl fill:#fce7f3,stroke:#db2777,color:#500724
    classDef mov fill:#dbeafe,stroke:#2563eb,color:#172554
    classDef fixed fill:#e5e7eb,stroke:#374151,color:#111827
```

| Stage | Guide | Paper by |
| --- | --- | --- |
| Background | [Foundations](foundations/README.md) | |
| Global placement | [ePlace](global-placement/eplace/README.md) | Lu, Chen, Chang, Sha, Huang, Teng, Cheng |
| | [SimPL](global-placement/simpl/README.md) | Kim, Lee, Markov |
| | [Kraftwerk2](global-placement/kraftwerk2/README.md) | Spindler, Schlichtmann, Johannes |
| Legalization | [Abacus](legalization/abacus/README.md) | Spindler, Schlichtmann, Johannes |
| Detailed placement | [FastDP](detailed-placement/fastdp/README.md) | Pan, Viswanathan, Chu |

The [glossary](glossary.md) has every symbol and term, and each algorithm in a few lines. The
[references](references.md) link to the papers.

**Where to start.** New to placement: read Foundations chapters 1 to 5, then any guide. If you know linear
algebra, chapters 1, 3 and 5 are enough. For a single algorithm, open its guide: it says what to read first.

## Viewing the pages

The formulas show on GitHub, on the [documentation site](https://coherent17.github.io/KTPlace/) and in the
Markdown preview of VS Code and Cursor. To run the site yourself:

```sh
make docs          # http://127.0.0.1:8000/KTPlace/, reloads on every save
make docs-build    # the strict build that CI runs
```

## Adding a guide

- Put it in `<stage>/<algorithm>/`. Its `README.md` has a summary, what to read first, the paper and the
  list of chapters; the chapters are `01-….md`, `02-….md`, each with "In the paper: §…" under the title and
  links to the previous and next one.
- Background that several guides need goes into `foundations/`, new terms into the glossary, new papers into
  the references.
- Add every page to `nav` in `mkdocs.yml`; the strict build fails on a missing page or a broken link.
