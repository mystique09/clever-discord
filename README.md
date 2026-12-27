# clever-discord (`v0.1.0`)

> [!WARNING]
> **Experimental — Not Production-Ready.** This library targets CleverLang `0.4` (beta) and relies on custom pure-CleverLang Gateway/REST clients and a vendored pure-CleverLang TLS 1.3 (`P-384`) engine (`vendor/tls13_p384`) that have not undergone a formal security audit. CleverLang's native `Net` runtime is currently POSIX-only (Linux/macOS), Voice is not implemented, and APIs may change before `1.0`. Use for experimentation, learning, and prototyping rather than production workloads.

Pure CleverLang Discord Bot library for **Discord Gateway v10** and **Discord REST API v10** — built end-to-end without OpenSSL, libcurl, or C wrappers.

- **Zero `unsafe`**, **zero `extern`** across all `src/*.clvr`, `examples/*.clvr`, and `vendor/tls13_p384/src/*.clvr`
- **Two Idiomatic Handler APIs** (unified on one event loop with zero indirect calls):
  - **Fluent `.on*` Callbacks** (`.onReady`, `.onResumed`, `.onMessage`, `.onCommand`, `.onSlash`, `.onInteraction`, `.onGuildCreate`, `.onError`): pass either **named functions** or **inline lambdas** returning pure `BotActions` — zero capability boilerplate inside callbacks and 100% unit-testable via `dispatchHandlersPure` in `clever test`!
  - **Stateful `trait BotHandler`** (Serenity-style): implement only the callbacks you care about (every method has a default empty body) on your own state struct with `&mut this`, `&mut DiscordBot`, and explicit capabilities (`net`, `rng`, `clock`, `out`).
- **Discord Gateway v10 (`wss://` over TLS 1.3)**: Sans-I/O protocol state machine (`GatewayMachine`) plus live sync & `suspend` async `GatewayClient` over `clever-ws` with jittered heartbeats, latency tracking, zombie detection, `OP_RECONNECT`/`OP_INVALID_SESSION` handling, `OP_RESUME` with `resume_gateway_url`, close-code classification (`4000`..`4014`), and exponential backoff
- **Discord REST API v10 (`https://` over TLS 1.3 + P-384)**: Vendored pure-CleverLang `tls13_p384` supporting ECDSA P-384 (`secp384r1` / `ecdsa-with-SHA384`) alongside P-256 (`WE6` for `discord.com` & `cdn.discordapp.com`, `WE1`/`WE2` for `gateway.discord.gg` — see [`docs/notes/vendored-tls-p384.md`](docs/notes/vendored-tls-p384.md) for rationale), HTTP/1.1 framing, RFC 9112 chunked transfer decoding, RFC 1952 `gzip` decompression, and binary-safe `multipart/form-data` file uploads
- **Discord Rate Limiting**: Per-route bucket store preserving major parameters (`channels/{id}`, `guilds/{id}`, `webhooks/{id}/{token}`), 50 req/sec global sliding window, and automatic HTTP `429` retry-after backoff
- **Rich Discord Primitives**: `Embed` / `MessageBuilder` / `SlashCommandDef` builders, `InteractionResponse` helpers (`replyText`, `replyEphemeral`, `replyEmbed`), redacted `BotToken` (`Show`), 64-bit `Snowflake` codec, permission bitfield helpers, and pure Ed25519 webhook interaction signature verification (`verifyDiscordInteractionSignature`)

## Quickstart

### 1. Fluent `.on*` Callbacks (Named Functions + Lambdas)

Pass named functions or inline lambdas directly to `.onReady`, `.onCommand`, `.onSlash`, `.onMessage`, etc. (see [`examples/ping_bot.clvr`](examples/ping_bot.clvr)):

```clever
import clever_discord.*

fun handlePing(bot: &BotView, msg: &Message, args: &String): BotActions =
  botActions()
    .reply(msg, "Pong! Gateway latency: ${bot.latencyMs}ms")
    .react(msg, "🏓")

partial fun main(io: Io): U8 {
  var net = io.net
  var rng = io.rng
  var clock = io.clock
  var out = io.out
  var err = io.err

  val tokBytes = io.args.env(b"DISCORD_TOKEN")
  if (tokBytes == null) { err.println("set DISCORD_TOKEN"); return 1u8 }
  val token = String.fromUtf8(tokBytes) ?: ""

  val res = discordBot(token)
    .intents(INTENT_DEFAULT_BOT)
    .prefix("!")
    .playing("CleverLang | !ping")
    .onReady { _, ready ->
      botActions().log("Ready as ${ready.user.username} in ${ready.guildCount} guilds")
    }
    .onCommand("ping", handlePing)
    .onCommand("echo") { _, msg, text ->
      botActions().reply(msg, text)
    }
    .onSlash("ping") { bot, inter ->
      botActions().respond(inter, replyText("Pong! Latency: ${bot.latencyMs}ms"))
    }
    .run(net, rng, clock, out)

  when (res) { is Ok -> 0u8; is Err -> { err.println(res.error); 1u8 } }
}
```

### 2. Stateful `trait BotHandler` (Serenity-Style)

When your bot holds mutable state (counters, caches, DB/Redis clients) or needs imperative I/O inside handlers, implement `BotHandler` (see [`examples/slash_bot.clvr`](examples/slash_bot.clvr)):

```clever
data CounterBot(val pings: U64)

impl BotHandler for CounterBot {
  fun onReady(&mut this, bot: &mut DiscordBot, net: &mut Net, rng: &mut Rng, clock: &mut Clock, out: &mut Out, ready: &ReadyData) {
    out.println("Logged in as ${ready.user.username}")
  }

  fun onCommand(&mut this, bot: &mut DiscordBot, net: &mut Net, rng: &mut Rng, clock: &mut Clock, out: &mut Out, msg: &Message, cmd: &ParsedCommand) {
    if (cmd.name == "ping") {
      val n = this.pings + 1u64
      this = CounterBot(n)
      val _ = bot.reply(net, rng, clock, msg, "Pong #${n}! (${bot.latencyMs()}ms)")
    }
  }
}

// In main:
var handler = CounterBot(0u64)
val _ = discordBot(token).runWith(net, rng, clock, out, handler)
```

## Examples

| Example | Token Required | What It Demonstrates |
|---|---|---|
| `examples/ping_bot.clvr` | `DISCORD_TOKEN` | Fluent `.on*` handler bot mixing named functions (`handlePing`, `handleInfo`) and inline lambdas (`!echo`, `/ping`, `onReady`, `Ctrl+C` shutdown) |
| `examples/slash_bot.clvr` | `DISCORD_TOKEN`, `DISCORD_APP_ID`, optional `DISCORD_GUILD_ID` | Stateful `trait BotHandler` (`SlashBotHandler`) registering `/hello [name]` & `/echo <text> [ephemeral]` and tracking live invocation counts |
| `examples/mock_gateway_test.clvr` | None | Self-contained TCP loopback test: local `WsHub` mock Gateway v10 exercising `OP_HELLO`, `OP_IDENTIFY`, `READY`, `OP_HEARTBEAT`/`ACK`, `MESSAGE_CREATE`, `INTERACTION_CREATE`, `OP_RECONNECT`, `OP_RESUME`, `RESUMED`, and Close `1000` |
| `examples/live_discord_probe.clvr` | None | Live smoke test against production Discord: `GET https://discord.com/api/v10/gateway` (TLS 1.3 P-384 `WE6` + gzip) + `wss://gateway.discord.gg` (`WE1` P-256 + RFC 6455) `OP_HELLO` check |

### Building & Running Examples

> [!NOTE]
> `clever.toml` currently resolves `clever_ws` via a local sibling path (`path = "../clever-ws"`). Clone [`mystique09/clever-ws`](https://github.com/mystique09/clever-ws) alongside this repository before running `clever lock --accept` or building examples.

On **Linux / macOS** (native CleverLang POSIX runtime):

```bash
# 1. Self-contained local Gateway v10 loopback integration test (no token needed)
clever c examples/mock_gateway_test.clvr --exe -o mock_gateway_test
./mock_gateway_test

# 2. Live production Discord TLS 1.3 + WSS smoke probe (no token needed)
clever c examples/live_discord_probe.clvr --exe -o live_discord_probe
./live_discord_probe

# 3. Run the Ping Bot (fluent `.on*` handlers)
clever c examples/ping_bot.clvr --exe -o ping_bot
DISCORD_TOKEN="your-bot-token" ./ping_bot

# 4. Run the Slash Command Bot (stateful `trait BotHandler`)
clever c examples/slash_bot.clvr --exe -o slash_bot
DISCORD_TOKEN="your-bot-token" DISCORD_APP_ID="123456789012345678" DISCORD_GUILD_ID="987654321098765432" ./slash_bot
```

On **Windows**:
- `clever check` and `clever test` run natively with full type-checking, effect checking, and property-based law testing (see [Verification](#verification) below).
- CleverLang `0.4.3`'s bundled `clever_io.c` native network runtime targets **POSIX** (`<arpa/inet.h>` — Linux / macOS / WSL2), so `clever c <file> --exe` builds inside WSL2/Linux/macOS.
- To build and run native Windows `.exe` binaries without WSL2, use the included Winsock2 host shim in [`examples/windows/`](examples/windows/README.md):

```powershell
clever c examples/ping_bot.clvr --caps=host -o ping_bot.c
clang -std=c11 -O2 ping_bot.c examples/windows/win_host.c -lws2_32 -lbcrypt -o ping_bot.exe
$env:DISCORD_TOKEN = "your-bot-token"
.\ping_bot.exe
```

## Verification

```powershell
$env:CLEVER_CACHE = "$HOME\.clever"
clever lock --accept
clever check src/clever_discord.clvr
clever check src/types.clvr
clever check src/json_codec.clvr
clever check src/ratelimit.clvr
clever check src/anchors.clvr
clever check src/rest.clvr
clever check src/gateway.clvr
clever check src/bot.clvr
clever check examples/ping_bot.clvr
clever check examples/slash_bot.clvr
clever check examples/mock_gateway_test.clvr
clever check examples/live_discord_probe.clvr
clever test src/laws.clvr --n 100
```

## Module Layout

| File | Responsibility |
|---|---|
| `src/clever_discord.clvr` | Root package overview and `CLEVER_DISCORD_VERSION` constant |
| `src/types.clvr` | `Snowflake`, redacted `BotToken`, intents, permission bitfield helpers, close-code classification, `User`, `Message`, `Embed`, `Channel`, `Guild`, `Interaction`, `SlashCommandDef`, `GatewayEvent`, `PresenceConfig` |
| `src/json_codec.clvr` | Pure Gateway v10 & REST v10 JSON encoders and decoders |
| `src/ratelimit.clvr` | Sans-I/O Discord per-route rate-limit buckets, major-parameter route normalization, and 50 req/s global window |
| `src/anchors.clvr` | Embedded DER trust anchors for Google Trust Services `WE1` (P-256), `WE2` (P-256), and `WE6` (P-384) |
| `src/rest.clvr` | Pure-CleverLang HTTP/1.1 + TLS 1.3 (`tls13_p384`) REST v10 client (sync & `suspend` async), chunked/gzip decoding, `multipart/form-data`, automatic 429 retries, and Ed25519 webhook signature verification |
| `src/gateway.clvr` | Sans-I/O `GatewayMachine` protocol state machine and live `GatewayClient` (sync & `suspend` async) over `clever-ws` |
| `src/bot.clvr` | `parsePrefixedCommand`, `BotView`, `BotAction`/`BotActions`, `trait BotHandler`, fluent `BotBuilder` (`.onReady`/`.onCommand`/`.onSlash`/etc. + `.run`/`.runWith`/`.runAsync`), and high-level `DiscordBot` |
| `src/laws.clvr` | 60 custom property-based and deterministic protocol & handler laws (`285` total with prelude/std: `243` ok, `0` failed via `clever test`) |
| `vendor/tls13_p384/` | Vendored pure-CleverLang TLS 1.3 engine extended with ECDSA P-384 (`secp384r1` + SHA-384) for Discord's `WE6` CA |
| `docs/notes/vendored-tls-p384.md` | Engineering note explaining why `tls13_p384` is vendored, Discord's live CA chains, and the upstream removal plan |
| `examples/` | Runnable `ping_bot.clvr`, `slash_bot.clvr`, `mock_gateway_test.clvr`, and `live_discord_probe.clvr` |
| `examples/windows/` | Optional native Windows Winsock2/BCrypt `--caps=host` shim (`win_host.c`) and PowerShell/Nushell build guide |

## License

`clever-discord` is licensed under the [MIT License](LICENSE).

The vendored TLS 1.3 engine in `vendor/tls13_p384/` is adapted from [`cleverlang/clever-libs`](https://github.com/cleverlang/clever-libs) and remains licensed under the **Apache License 2.0 WITH LLVM-exception** (see [`vendor/tls13_p384/LICENSE`](vendor/tls13_p384/LICENSE) and [`vendor/tls13_p384/NOTICE`](vendor/tls13_p384/NOTICE)).
