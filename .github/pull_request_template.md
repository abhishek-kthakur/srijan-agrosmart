## What and why

<!-- One logical change. Link the issue: Closes #… -->

## Affected

- [ ] Node A  - [ ] Node B  - [ ] Node C  - [ ] PRAGYA HMI  - [ ] Shared libraries  - [ ] Cloud  - [ ] Docs / tools

## Checks

- [ ] `python -I tests/run_tests.py` passes
- [ ] `python -I tools/build_all.py` builds every variant
- [ ] `python -I tools/lint_sources.py` is clean
- [ ] A host test covers any changed rule
- [ ] Wiring document updated if pins or parts changed
- [ ] `CHANGELOG.md` updated under *Unreleased*

## Safety

- [ ] This change cannot leave the pump or valve on when it should be off
- [ ] Safety limits stay enforced on the node that owns the hardware
- [ ] Protocol change? `LORA_PROTOCOL_VERSION` bumped and all three nodes updated together
- [ ] No secrets, keys or WiFi passwords in the diff

## Tested on hardware

<!-- Which nodes, which build mode, what you observed. Paste the key log lines. "Not tested on hardware" is an honest answer. -->
