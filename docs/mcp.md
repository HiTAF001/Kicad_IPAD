# The AI door (MCP server)

Status: first step, branch `phase-mcp` (2026-12-21). Board tools only; schematic tools come next.

## Goal

Let people connect their own AI to Netloom and have it draw boards (later schematics) in the open
document, on the tablet, without KiCad. Netloom is the tool layer; the agent layer (any MCP client:
an orchestrating agent, Claude Code, an IDE, a desktop assistant) runs on the user's computer with
the user's own AI account. Netloom ships no AI and holds no API key.

## Decision

Netloom serves the **Model Context Protocol** itself (JSON-RPC 2.0, protocol versions
2025-06-18, 2025-03-26 and 2024-11-05), with its own tools over the C++ core. Reasons:

- How the agent layer we want to support talks to KiCad today is not known yet. MCP is what agent
  layers speak to tools, so any of them can use Netloom as one more MCP server.
- KiCad's IPC API (protobuf over NNG, a running KiCad 9+) could be served later as a second
  adapter over the same tool code if KiCad-only MCP servers should work unchanged. It is a local
  socket API and a large surface; not needed for the first step.
- A separate process talking a protocol keeps licences apart: an agent's code never links with
  Netloom (GPL), and Netloom never contains agent code.
- Public KiCad MCP servers work the same way towards the AI. Konnect (AGPL-3.0, Rust, archived
  in 2026) for example serves MCP over stdio or Streamable HTTP, edits boards through a running
  KiCad 10's IPC API, writes schematics as files and runs kicad-cli for DRC, ERC and exports.
  Netloom's door speaks the same MCP transports but needs no KiCad: the tools work on the open
  document, also on the tablet. Nothing of such servers is copied; only the protocol is shared.
- Any MCP client can connect (no client-specific code): agent layers, Claude Code, IDEs,
  desktop assistants.

**Tablet first** (Fatih's choice): the door lives in the core, so iPad and Android serve the same
tools; kpcli serves them on the desktop for tests and for desktop use.

## Shape

```
AI client (user's computer) --HTTP, local network--> McpHttpDoor (socket threads, queue)
                                                       | Pump() on the app's main thread
kpcli (stdin/stdout lines) ---------------------------> McpServer (JSON-RPC, tools)
                                                       | McpHost: open doc, board, ask, save
                                                       v
                                              kp_doc / kp_board (core edit API)
```

- `core/src/mcp_server.*` — protocol and tools; no files, no sockets. The host (the app via the
  C API `kp_mcp_*`, or kpcli) gives it the open document, rebuilds its board after a change,
  asks the user, and saves.
- `core/src/mcp_http.*` — MCP "Streamable HTTP": one endpoint `/mcp`, `POST` of one JSON-RPC
  message, reply as `application/json` (no server-sent events), `202` for notifications, `GET`
  `405`, `DELETE` ends the session. Socket threads only queue requests; the server runs on the
  thread that calls `Pump()` (the app's main thread), so it never races the UI over the document.
- `core/src/mcp_capi.cpp` — `kp_mcp_*` in `kpcore.h` for Swift and Kotlin (JNI).
- `kpcli mcp <board> [--http [HOST:]PORT] [--code CODE] [--allow-save]` — stdio by default.

## Rules

- Every tool call that changes the board is **one undo step**; the user can undo it in the app.
  `undo` undoes the AI's own last change only, and only if nothing was changed after it.
- After a change the result carries a **DRC summary** (errors, warnings, unconnected, change since
  the last check); `run_drc` lists the violations.
- The AI works on the **open document only**: no tool takes a file path, nothing is read or
  written outside the project.
- **Saving needs the user's OK**: `save` asks the user (a dialog in the app; kpcli answers with
  `--allow-save`), then the host writes the file the usual way.
- **Pairing and consent**: the door is off until the user opens it. It then shows the address and a
  pairing code; every request needs `Authorization: Bearer <code>`. A client's `initialize` asks
  the user ("<client> wants to edit this board"). One session at a time; a new `initialize`
  asks again. Ten wrong codes close the door. Requests with an `Origin` header (web pages, DNS
  rebinding) are refused. The code changes every time the door opens.
- Listening: kpcli binds `127.0.0.1` unless told otherwise; the apps bind the local network only
  while the door is open and the app is in front. Never beyond the local network.
- Known limit: plain HTTP on the local network (the code travels unencrypted inside the LAN).
  TLS with a pinned self-signed certificate is a later step.

## Tools (first step)

Units are millimetres in KiCad's board frame (x right, y down); angles in degrees. Items are
named by `id`: the KiCad UUID where the file has one, else `track:N` / `arc:N` / `via:N`
(valid until the next change). Footprints are named by reference.

| tool | does |
| --- | --- |
| `board_info` | name, size, layers, counts, unconnected, modified, undo label |
| `list_footprints` | reference, value, library id, position, angle, side, pads (filter, paging) |
| `get_footprint` | one footprint with its pads: number, position, net, layers, size, drill |
| `list_nets` | nets with pad counts (filter, paging) |
| `list_tracks` | tracks and arcs (filter by net / layer, paging) |
| `list_vias` | vias (filter by net, paging) |
| `add_track` | an exact polyline on one copper layer; net by name or taken from the copper at its ends |
| `route` | the pencil router: a stroke becomes 45° tracks, vias at layer changes, other nets pushed aside; refuses shorts |
| `add_via` | a through via; net by name or from the copper at the point |
| `move_footprint` | to an absolute position |
| `rotate_footprint` | to an absolute angle |
| `delete_item` | a track, arc, via, zone (by id) or footprint (`footprint:REF`) |
| `run_drc` | errors and warnings with positions and messages |
| `undo` | the AI's own last change |
| `save` | asks the user, then saves |

## Connecting a client

```sh
# desktop, stdio
claude mcp add netloom -- kpcli mcp board.kicad_pcb
# tablet (address and code shown in the app's AI door panel)
claude mcp add --transport http netloom http://192.168.1.23:8765/mcp \
    --header "Authorization: Bearer XXXX-XXXX-XXXX"
```

## Next

Schematic tools (`kp_sch_doc`: wires, labels, symbols from the embedded library, ERC), placing
footprints from the embedded library, zones and fills, net classes; the app panel (open/close,
address + code, consent and save dialogs, activity log) on iPad and Android; TLS.
