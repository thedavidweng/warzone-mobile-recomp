# LAN play

One player hosts a match and another joins it over the local network. No official server is involved.

This has been tested on Nuketown Team Deathmatch with two copies of the game on one Mac. It has not been tested between two computers, across different operating systems, or with more than two players.

## Host and join

Both players need version 4.5.2 and must be in the lobby. For a match on Verdansk, both need the map [downloaded](launcher.md#choose-the-downloads).

1. On the host, press `F10`, open **LAN** and select **Host**.
2. On the other computer, open **LAN** and select **Scan**. When the status shows `FOUND` and an IP address, enter that address and select **Join**. Scanning does not join by itself. If nothing is found, enter the host's address by hand.
3. When the host sees the other player in the party, the host opens **Play** and selects **Launch match**.
4. Select **Leave** in the LAN tab to leave. The host's match keeps running.

The game uses UDP ports 28960 to 28999. If the players cannot find each other, allow these ports in the host's firewall.

## Without the menu

Environment variables:

| Variable | Meaning |
| --- | --- |
| `WZM_LAN_ROLE` | `host` or `client`. A client without `WZM_LAN_HOST` scans and joins the first host it finds |
| `WZM_LAN_HOST` | Host address for a client |
| `WZM_LAN_PORT` | Game port, 28960 to 28969. Other values are ignored |

You can also write one of these commands to `wzm_lan.flag` in the `run` folder of a running game: `host 28960`, `scan`, `join 127.0.0.1`, `leave`.

## Two copies on one computer

This is how the feature is tested. With 16 GB of memory, loading the level in both copies at once is too much. Pause the client before the host loads the level, and resume it when the host accepts the client's start response (`strt_resp` in the log).

Check that both copies stay in the port range:

```sh
lsof -nP -iUDP:28960-28999
```

## How it works

LAN play uses the game's own system-link party code. The client connects to the host's server and never starts a local match in its place.

- `runtime/wzmnet.c` carries the UDP traffic and handles discovery. `getifaddrs` in `runtime/shims_io.c` lets the game's network library see the local addresses.
- `targets/4.5.2/match_452.c` contains five LAN hooks (`0x3b66f1c`, `0x1623de0`, `0x16140c8`, `0x3ba1708`, `0x3f244bc`), and `code_patches.txt` has two party-state patches.
- The host starts a party with `PartyHost_StartLobby`. The client joins with `PartyJoin` after the encrypted `bdDTLS` handshake, then goes through the engine's normal sequence: `getchallenge`, `connect`, `connectResponse`, `strt_cmd`, `strt_resp`.
- On the host, `SV_PacketEvent` (`0x3cf0998`) passes remote packets to `SV_PacketDispatch`, and `SV_DirectConnect` creates the remote player.
- The client loads the level synchronously through `0x3abaf4c`, then returns the loader to idle with `0x3abb0d8(0)`. The `global_stream_cfwd` asset (`0x1730230`, `0x367bde0`) must stay loaded, or the host and client checksums differ.
- The hook at `0x15db3dc` ignores repeated party-start requests once the remote connection exists.
- Bots for solo matches are requested only outside LAN matches. Requesting seven of them in a two-player LAN party dropped the host to 0 FPS.

In the last recorded test, the host kept rendering for 35 seconds after the client left normally (32.1 FPS) and after the client was killed (56.8 FPS).
