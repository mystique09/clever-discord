# Why `clever-discord` Vendors `tls13_p384`

> [!NOTE]
> `vendor/tls13_p384/` is a temporary, pure-CleverLang (`0 unsafe`, `0 extern`, `caps = []`) fork of upstream `tls13` (`0.3.0`) that adds **ECDSA P-384 / SHA-384** certificate and handshake verification so `clever-discord` can talk to Discord's production REST API (`discord.com`) and CDN (`cdn.discordapp.com`) without OpenSSL, libcurl, or C FFI.

## The Problem: Discord's Live Certificate Chains

Probing Discord's production TLS 1.3 endpoints reveals two different Google Trust Services (GTS) intermediate CAs:

| Discord Host | Leaf Key | Certificate Signature Algorithm | Issuing CA Intermediate | Upstream `tls13 0.3.0` |
|---|---|---|---|---|
| `gateway.discord.gg` | ECDSA P-256 | `ecdsa-with-SHA256` (`1.2.840.10045.4.3.2`) | Google Trust Services **WE1** (ECDSA P-256, valid until 2029-02-20) | Works out of the box |
| `discord.com` | ECDSA P-256 | `ecdsa-with-SHA384` (`1.2.840.10045.4.3.3`) | Google Trust Services **WE6** (ECDSA P-384, valid until 2029-10-24) | Fails X.509 verification |
| `cdn.discordapp.com` | ECDSA P-256 | `ecdsa-with-SHA384` (`1.2.840.10045.4.3.3`) | Google Trust Services **WE6** (ECDSA P-384, valid until 2029-10-24) | Fails X.509 verification |

Because `gateway.discord.gg` is issued by **WE1** (P-256), `clever-ws` connects to Discord Gateway v10 directly using stock upstream `tls13` (`sha256:d4199ecc...`) with the WE1/WE2 anchors in [`src/anchors.clvr`](../../src/anchors.clvr).

However, `discord.com/api/v10/...` (REST API) and `cdn.discordapp.com` are issued by **WE6**, whose CA key is **ECDSA P-384 (`secp384r1`)** and which signs leaf certificates using **`ecdsa-with-SHA384`**.

## Why Stock Upstream `tls13` Fails on `discord.com`

Upstream `tls13` (`0.3.0`, from [`cleverlang/clever-libs`](https://github.com/cleverlang/clever-libs)) intentionally keeps its X.509 and TLS handshake verifiers minimal:

1. **Key & signature support**: Upstream `tls13` only implements **Ed25519** and **ECDSA P-256 + SHA-256** (`ecdsa_secp256r1_sha256`, TLS SignatureScheme `0x0403`). It does not recognize `secp384r1` SubjectPublicKeyInfo (`1.3.132.0.34`), `ecdsa-with-SHA384` (`1.2.840.10045.4.3.3`), or `ecdsa_secp384r1_sha384` (`0x0503`).
2. **Single-hop trust model**: Its `wire/x509.clvr` verifies an end-entity leaf certificate directly against a configured trust anchor (no multi-hop intermediate chain walking), so the issuing intermediate (`WE6` for REST, `WE1`/`WE2` for Gateway) must itself be passed as a trust anchor and verified with its native curve.

## Alternatives Considered

| Option | Why We Rejected It |
|---|---|
| **C FFI / OpenSSL / libcurl wrapper** | Breaks `0 unsafe`, `0 extern`, and `caps = []`, and introduces native C library linkage and platform deployment overhead. |
| **Pinning Discord's leaf certificate directly** | Leaf certs rotate every ~60–90 days; hardcoding a leaf would silently break bots every few months. Pinning the GTS intermediates (`WE1`, `WE2`, `WE6`, valid through 2029) survives leaf rotations cleanly. |
| **Requiring an external local TLS reverse proxy** | Poor developer experience — users shouldn't have to run Caddy/nginx/stunnel just to run a Discord bot. |
| **Vendoring `tls13` + porting P-384/SHA-384 from `clever-x509`** | **Chosen.** Keeps the entire library 100% pure CleverLang (`0 unsafe`, `0 extern`, `caps = []`), passes real production TLS 1.3 (`X25519MLKEM768` + `WE6` P-384) against `discord.com`, and isolates the delta to one removable directory. |

## What Was Added in `vendor/tls13_p384/`

Rather than inventing new cryptography from scratch, `vendor/tls13_p384/` adapts the existing pure-CleverLang P-384 and SHA-384 implementations from upstream `cleverlang/clever-libs/crypto/x509` (`clever-x509`):

- `vendor/tls13_p384/src/crypto/p384.clvr` — ECDSA P-384 (`secp384r1`) signature verification (adapted from `clever-x509`).
- `vendor/tls13_p384/src/crypto/sha384.clvr` — SHA-384 hashing for public certificate/transcript data (adapted from `clever-x509`).
- `vendor/tls13_p384/src/crypto/sign.clvr` — Wires P-384 verification alongside Ed25519 and P-256.
- `vendor/tls13_p384/src/wire/x509.clvr` — Adds `KEY_P384`, `SPKI_P384_ALG` (OID `1.3.132.0.34`), and `ALG_ECDSA_SHA384` (OID `1.2.840.10045.4.3.3`) so leaf certificates issued by `WE6` verify end-to-end.
- `vendor/tls13_p384/src/proto/handshake.clvr` — Advertises and verifies TLS 1.3 `ecdsa_secp384r1_sha384` (`0x0503`) in addition to Ed25519 and P-256.

The trust anchors (`WE1`, `WE2`, `WE6`) live in [`src/anchors.clvr`](../../src/anchors.clvr) and are kept separate from `vendor/tls13_p384/`.

## Security & Licensing

- **Capability isolation**: `clever.toml` declares `tls13_p384 = { path = "vendor/tls13_p384", caps = [] }`, so CleverLang's effect system guarantees the vendored TLS engine cannot perform I/O, touch the filesystem, or call `unsafe`/`extern`.
- **Audit status**: Like the rest of `clever-discord`, `vendor/tls13_p384/` has **not** undergone an independent cryptographic security audit and is experimental.
- **License**: `vendor/tls13_p384/` preserves the upstream **Apache License 2.0 WITH LLVM-exception** (`Copyright 2026 betterclever`) in [`vendor/tls13_p384/LICENSE`](../../vendor/tls13_p384/LICENSE) and documents all derived additions in [`vendor/tls13_p384/NOTICE`](../../vendor/tls13_p384/NOTICE).

## Removal Plan

Once upstream `tls13` in [`cleverlang/clever-libs`](https://github.com/cleverlang/clever-libs) adds ECDSA P-384 / `ecdsa_secp384r1_sha384` support:

1. Replace `tls13_p384 = { path = "vendor/tls13_p384", caps = [] }` in `clever.toml` with the hash-pinned upstream `tls13` package.
2. Update the `import tls13_p384.*` lines in `src/rest.clvr` to `import tls13.*`.
3. Delete `vendor/tls13_p384/` and re-run `examples/live_discord_probe.clvr` and `clever test src/laws.clvr --n 100`.
