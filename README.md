# clever-discord

Pure CleverLang Discord Bot library for **Discord Gateway v10** and **Discord REST API v10** — built end-to-end without OpenSSL, libcurl, or C wrappers.

- **Zero `unsafe`**, **zero `extern`** across all `src/*.clvr`, `examples/*.clvr`, and `vendor/tls13_p384/src/*.clvr`
- **Discord Gateway v10 (`wss://` over TLS 1.3)**: Sans-I/O protocol state machine (`GatewayMachine`) plus live sync & `suspend` async `GatewayClient` over `clever-ws` with jittered heartbeats, latency tracking, zombie detection, `OP_RECONNECT`/`OP_INVALID_SESSION` handling, `OP_RESUME` with `resume_gateway_url`, close-code classification (`4000`..`4014`), and exponential backoff
- **Discord REST API v10 (`https://` over TLS 1.3 + P-384)**: Vendored pure-CleverLang `tls13_p384` supporting ECDSA P-384 (`secp384r1` / `ecdsa-with-SHA384`) alongside P-256 (`WE6` for `discord.com` & `cdn.discordapp.com`, `WE1`/`WE2` for `gateway.discord.gg`), HTTP/1.1 framing, RFC 9112 chunked transfer decoding, RFC 1952 `gzip` decompression, and binary-safe `multipart/form-data` file uploads
- **Discord Rate Limiting**: Per-route bucket store preserving major parameters (`channels/{id}`, `guilds/{id}`, `webhooks/{id}/{token}`), 50 req/sec global sliding window, and automatic HTTP `429` retry-after backoff
- **Rich Bot Ergonomics**: Fluent `discordBot(token)` builder, `DiscordBot` high-level sync + `suspend` async API, prefixed command parser (`parsePrefixedCommand`), rich `Embed` / `MessageBuilder` / `SlashCommandDef` builders, `InteractionResponse` helpers (`replyText`, `replyEphemeral`, `replyEmbed`), redacted `BotToken` (`Show`), 64-bit `Snowflake` codec, permission bitfield helpers, and pure Ed25519 webhook interaction signature verification (`verifyDiscordInteractionSignature`)

## Quickstart

Create a bot that responds to `!ping`, `!info`, `!echo`, and `/ping` (see [`examples/ping_bot.clvr`](examples/ping_bot.clvr)):

```clever
import clever_discord.*

partial fun main(io: Io): U64 {
  var net = io.net
  var rng = io.rng
  var clock = io.clock
  var out = io.out
  var err = io.err

  val tokBytes = io.args.env(b"DISCORD_TOKEN")
  if (tokBytes == null) {
    err.println("error: set DISCORD_TOKEN environment variable")
    return 1u64
  }
  val token = String.fromUtf8(tokBytes) ?: ""

  var bot = discordBot(token)
    .intents(INTENT_DEFAULT_BOT)
    .prefix("!")
    .playing("CleverLang | !ping")
    .build()

  net.trapSignals()
  val connRes = bot.connect(net, rng, clock)
  when (connRes) {
    is Ok -> {}
    is Err -> { err.println("connect failed: ${connRes.error}"); return 1u64 }
  }

  while (bot.isRunning() && net.stopped() == 0u64) {
    val evRes = bot.nextEvent(net, rng, clock)
    when (evRes) {
      is Err -> { err.println("gateway error: ${evRes.error}"); break }
      is Ok -> {
        val evOpt = evRes.value.share()
        if (evOpt != null) {
          val ev: GatewayEvent = evOpt
          when (ev) {
            is GatewayEvent.Ready -> {
              val r = ev.ready.share()
              out.println("Ready as ${r.user.username} (${r.user.id.toString()}) in ${r.guildCount} guilds")
            }
            is GatewayEvent.MessageCreate -> {
              val msg = ev.message.share()
              val cmdOpt = bot.matchCommand(msg)
              if (cmdOpt != null) {
                val cmd: ParsedCommand = cmdOpt
                if (cmd.name == "ping") {
                  val r1 = bot.reply(net, rng, clock, msg, "Pong! Gateway latency: ${bot.latencyMs()}ms")
                  val r2 = bot.react(net, rng, clock, msg, "🏓")
                  when (r1) { is Ok -> {}; is Err -> err.println("reply failed: ${r1.error}") }
                  when (r2) { is Ok -> {}; is Err -> err.println("react failed: ${r2.error}") }
                }
              }
            }
            is GatewayEvent.InteractionCreate -> {
              val inter = ev.interaction.share()
              if (inter.kind == INTERACTION_APPLICATION_COMMAND && inter.commandName == "ping") {
                val _ = bot.respond(net, rng, clock, inter, replyText("Pong! Latency: ${bot.latencyMs()}ms"))
              }
            }
            else -> {}
          }
        }
      }
    }
  }

  bot.shutdown(net, rng)
  0u64
}
```

## Examples

| Example | Token Required | What It Demonstrates |
|---|---|---|
| `examples/ping_bot.clvr` | `DISCORD_TOKEN` | Full bot with `Ctrl+C` (`net.trapSignals()`), `!ping` + 🏓 reaction, `!info` rich Embed, `!echo`, and `/ping` interaction |
| `examples/slash_bot.clvr` | `DISCORD_TOKEN`, `DISCORD_APP_ID`, optional `DISCORD_GUILD_ID` | Registers `/hello [name]` & `/echo <text> [ephemeral]` via REST and replies with `replyEmbed` / `replyEphemeral` |
| `examples/mock_gateway_test.clvr` | None | Self-contained TCP loopback test: local `WsHub` mock Gateway v10 exercising `OP_HELLO`, `OP_IDENTIFY`, `READY`, `OP_HEARTBEAT`/`ACK`, `MESSAGE_CREATE`, `INTERACTION_CREATE`, `OP_RECONNECT`, `OP_RESUME`, `RESUMED`, and Close `1000` |
| `examples/live_discord_probe.clvr` | None | Live smoke test against production Discord: `GET https://discord.com/api/v10/gateway` (TLS 1.3 P-384 `WE6` + gzip) + `wss://gateway.discord.gg` (`WE1` P-256 + RFC 6455) `OP_HELLO` check |

### Building & Running Examples

On **Linux / macOS** (native CleverLang POSIX runtime):

```bash
# 1. Self-contained local Gateway v10 loopback integration test (no token needed)
clever c examples/mock_gateway_test.clvr --exe -o mock_gateway_test
./mock_gateway_test

# 2. Live production Discord TLS 1.3 + WSS smoke probe (no token needed)
clever c examples/live_discord_probe.clvr --exe -o live_discord_probe
./live_discord_probe

# 3. Run the Ping Bot
clever c examples/ping_bot.clvr --exe -o ping_bot
DISCORD_TOKEN="your-bot-token" ./ping_bot

# 4. Run the Slash Command Bot (guild registration is instant; omit DISCORD_GUILD_ID for global)
clever c examples/slash_bot.clvr --exe -o slash_bot
DISCORD_TOKEN="your-bot-token" DISCORD_APP_ID="123456789012345678" DISCORD_GUILD_ID="987654321098765432" ./slash_bot
```

On **Windows**:
- `clever check` and `clever test` run natively with full type-checking, effect checking, and property-based law testing (see [Verification](#verification) below).
- CleverLang's built-in `cleverlibc` native network runtime targets POSIX (Linux/macOS); on Windows, compiled C output (`clever c <file> -o out.c --caps=host`) can be linked against a lightweight Winsock2 host harness for live socket runs, or cross-compiled directly for Linux via `clever c <file> --exe --platform linux-x86_64 -o prog`.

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
| `src/bot.clvr` | `parsePrefixedCommand`, fluent `BotBuilder` (`discordBot`), and high-level `DiscordBot` API (sync & `suspend` async) |
| `src/laws.clvr` | Property-based and deterministic protocol verification laws (`clever test`) |
| `vendor/tls13_p384/` | Vendored pure-CleverLang TLS 1.3 engine extended with ECDSA P-384 (`secp384r1` + SHA-384) for Discord's `WE6` CA |
| `examples/` | Runnable `ping_bot.clvr`, `slash_bot.clvr`, `mock_gateway_test.clvr`, and `live_discord_probe.clvr` |
