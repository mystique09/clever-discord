# Native Windows Host Shim (`--caps=host`)

CleverLang `0.4.3`'s bundled `clever_io.c` runtime targets POSIX (`<arpa/inet.h>`), so `clever c <file> --exe` builds natively on Linux, macOS, and WSL2.

If you want to compile and run `clever-discord` bots directly as native Windows `.exe` binaries (without WSL2), compile with `--caps=host` and link against [`win_host.c`](win_host.c) (Winsock2 + BCrypt + Win32 `Ctrl+C` handler).

## Prerequisites

- `clever` (`0.4.3+`) on `PATH` with `CLEVER_CACHE` set
- `clang` on `PATH` (with Windows SDK / MSVC linker for `-lws2_32 -lbcrypt`)

## Building & Running (PowerShell)

```powershell
$env:CLEVER_CACHE = "$HOME\.clever"
clever lock --accept

# 1. Live production Discord TLS 1.3 + WSS smoke probe (no token needed)
clever c examples/live_discord_probe.clvr --caps=host -o live_discord_probe.c
clang -std=c11 -O2 live_discord_probe.c examples/windows/win_host.c -lws2_32 -lbcrypt -o live_discord_probe.exe
.\live_discord_probe.exe

# 2. Ping Bot (fluent .on* handlers, Ctrl+C for clean Close 1000 shutdown)
clever c examples/ping_bot.clvr --caps=host -o ping_bot.c
clang -std=c11 -O2 ping_bot.c examples/windows/win_host.c -lws2_32 -lbcrypt -o ping_bot.exe
$env:DISCORD_TOKEN = "your-bot-token"
.\ping_bot.exe

# 3. Slash Command Bot (stateful trait BotHandler)
clever c examples/slash_bot.clvr --caps=host -o slash_bot.c
clang -std=c11 -O2 slash_bot.c examples/windows/win_host.c -lws2_32 -lbcrypt -o slash_bot.exe
$env:DISCORD_TOKEN = "your-bot-token"
$env:DISCORD_APP_ID = "123456789012345678"
$env:DISCORD_GUILD_ID = "987654321098765432"   # optional
.\slash_bot.exe
```

## Building & Running (Nushell)

```nu
$env.CLEVER_CACHE = ($env.USERPROFILE | path join ".clever")
clever lock --accept

clever c examples/ping_bot.clvr --caps=host -o ping_bot.c
clang -std=c11 -O2 ping_bot.c examples/windows/win_host.c -lws2_32 -lbcrypt -o ping_bot.exe
with-env { DISCORD_TOKEN: "your-bot-token" } { .\ping_bot.exe }
```

> [!NOTE]
> `win_host.c` supports the synchronous bot examples (`live_discord_probe.clvr`, `ping_bot.clvr`, `slash_bot.clvr`). `examples/mock_gateway_test.clvr` uses `suspend` coroutines + `Net.poller()`, so run that example on Linux, macOS, or WSL2.
