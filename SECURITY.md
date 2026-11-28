# Security policy

SRIJAN AgroSmart controls physical equipment: a pump and a valve. A security fault can waste water,
flood a field or burn out a motor, so reports are taken seriously.

## Reporting a vulnerability

Please **do not open a public issue** for a security problem. Use GitHub's
**Security → Report a vulnerability** (private advisory) on this repository instead, with:

- the affected node(s) and firmware version (printed at boot);
- what an attacker can do and what they need (radio range, physical access, network access);
- steps to reproduce, or a captured frame / log.

You will get an acknowledgement within 7 days. Fixes are released as a new version and noted in
[`CHANGELOG.md`](CHANGELOG.md).

## Security model in brief

```mermaid
flowchart LR
    subgraph radio["433 MHz radio (anyone in range can listen and transmit)"]
        A["Node A"] -- "sensor record" --> B["Node B"]
        B -- "command + freshness token" --> C["Node C"]
        C -- "heartbeat issues a new token" --> B
    end
    B -- "HTTPS" --> CL[("Cloud")]
```

| Threat | Defence |
|---|---|
| Forged or altered frames | CRC16 always; with SRIJAN on, **AES-128-GCM** authentication per link (A–B and B–C keys differ) |
| Replaying a recorded command later | **Freshness token** from Node C's heartbeat, valid only briefly; with SRIJAN on, also per-boot sequence numbers with a persisted replay floor |
| A command asking for too much water | Node C clamps volume and runtime to its own absolute ceilings, whatever the command says |
| Leaked credentials | `secrets.h` and `srijan_keys.h` are git-ignored; only `*.example` templates are tracked |

Full design, threat model and the flash-erase rule: [`libraries/SRIJAN_Security/docs/DESIGN.md`](libraries/SRIJAN_Security/docs/DESIGN.md).

## Known limitations

- SRIJAN link security is **off by default**; enable it on all three nodes together for a field deployment.
- Keys are stored in plain flash; encrypted NVS and ESP32 flash encryption are planned.
- The radio can be jammed; the system then fails closed (no commands, pump stays off) rather than open.
