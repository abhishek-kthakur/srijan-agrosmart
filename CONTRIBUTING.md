# Contributing to SRIJAN · AgroSmart

This project switches real pumps and valves in a field. Every change is judged first by one question:
**can it leave water running when it should not?** The rules below exist to keep the answer "no".

## Workflow

```mermaid
flowchart LR
    I["Issue<br/>bug / feature"] --> BR["Branch<br/>feat/… fix/…"] --> CODE["Change<br/>+ host test"] --> LOCAL["Local checks<br/>tests · build · lint"] --> PR["Pull request<br/>template filled"] --> CI{"CI green?"}
    CI -- no --> CODE
    CI -- yes --> REV["Review"] --> MAIN(["main"])
    MAIN --> BENCH["Bench test on hardware<br/>before any field flash"]
```

1. **Open or pick an issue** so the problem is written down before the fix.
2. **Branch from `main`:** `feat/<topic>`, `fix/<topic>`, `docs/<topic>`.
3. **Change the code and add or update a host test** for any rule you touch.
4. **Run the local checks** (below). All must pass.
5. **Open a pull request** with the template filled in, including how it was tested on hardware.
6. **Merge only with green CI.** Firmware reaches a field node only after a bench test.

## Local checks

```bash
python -I tests/run_tests.py              # host unit tests (no board needed)
python -I tools/build_all.py              # compile every firmware variant
python -I tools/check_shared_headers.py   # wire contract exists once
python -I tools/check_includes.py         # include graph is clean
python -I tools/lint_sources.py           # whitespace / line endings (--fix repairs)
```

## Commit messages: Conventional Commits

```
<type>(<scope>): <what changed, imperative, lower case>

<why it changed and how it was verified>
```

| type | use for | scope |
|---|---|---|
| `feat` | new behaviour | `nodeA` `nodeB` `nodeC` `hmi` `srijan` `common` |
| `fix` | wrong behaviour corrected | `tools` `tests` `docs` |
| `docs` | documentation only | |
| `test` | tests only | |
| `refactor` | same behaviour, better code | |
| `style` | formatting only | |

One logical change per commit. Example: `fix(nodeA): read the ZTS-3002 soil probe through the MAX485's stray turnaround byte`.

## Engineering rules

- **Safety limits live on the node that owns the hardware.** Node C never trusts Node B's runtime or volume blindly.
- **Fail closed.** Unknown, stale or faulty means the pump stays off.
- **Pure logic is hardware-free** and has a host test. Task files only gather inputs and drive pins.
- **The wire contract exists once** in `libraries/AgroSmart_Common/`. Change it only together with every node, and bump `LORA_PROTOCOL_VERSION`.
- **Pins change only together with their wiring document**; `tests/test_pin_map*.py` checks both.
- **No secrets in git.** Credentials go in `secrets.h`, keys in `srijan_keys.h`; only `*.example` files are tracked.
- **No unmeasured numbers.** A current, battery life or flow figure in the docs must come from a measurement or say that it is an estimate.

## Hardware changes

A change to wiring, power or a part needs, in the same pull request:
the pin map (`pins.h`), the wiring document (`docs/hardware/*-wiring*.md`), the bring-up sketch if it checks that part,
and a note of the bench measurement that confirmed it.
