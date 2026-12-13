# netplay-servers

The servers, matchmaking and hosting that the [mGBA fork](https://github.com/RollinJay/mGBA-Nakama) and the [melonDS fork](https://github.com/RollinJay/melonDS-Nakama) share. They work as in the [IKEMEN GO Nakama fork](https://github.com/RollinJay/IkemenGo-Nakama). Both emulators carry the same copy; change both together. Qt 5 or 6, MIT license (the Lua modules under `hosting/modules/` have licenses of their own beside them).

| Files | What they do |
|---|---|
| `ServerList` | The servers to choose from (the official ones, the player's own, and those from files), their pings, the choice, and the player's region |
| `Regions`, `MatchSearch` | The regions, and a search that starts in the player's own region, goes on to the nearby ones, then worldwide |
| `ServerListDialog` | The window for both |
| `HostWindow` | The window that runs a server on this computer |
| `Room` | A friends' room, through the program `nakama-room`. The [Nakama Matchmaker](https://github.com/RollinJay/Nakama-Matchmaker) has a copy too |
| `RoomWindow` | The window that opens one or joins one |
| `hosting/Server*` | Starts and stops Nakama and its database. From the [Nakama Matchmaker](https://github.com/RollinJay/Nakama-Matchmaker) launcher |
| `hosting/ProgramInstaller` | Downloads the Nakama and PostgreSQL versions that IKEMEN Server Host pins, checking their SHA-256 |
| `hosting/modules` | The Lua modules of a hosted server: the region matchmaking (IKEMEN GO's `ikemen_regions.lua`), the server's message, and the melonDS game channels |

## Official servers

An emulator looks for `servers.json` in `online/` next to its program, in `share/<program>/online/` and, on macOS, in `Resources/online/`. It has the form of IKEMEN GO's `data/online/servers.json`; a server's `"device_id_scope": "server"` says that someone else runs it, so it never learns the account of the others. Without the file, players add servers themselves.

## Friends' rooms

A room is a private server that a player opens on their own computer for friends, who enter it with a code; it works without any other server. While the player is in one, it is in the server list (or, as a lobby, the game starts at once). Others see a made-up IP address for each player; the real one is hidden unless the player turns that off, to connect directly. [What it is and how it works](https://github.com/RollinJay/IkemenGo-Nakama/blob/main/nakama/room/README.md).

`nakama-room`, built from the IKEMEN GO fork's `nakama/room` (Go 1.27: `CGO_ENABLED=0 go build ./cmd/nakama-room`), goes beside the emulator's program, or in `../libexec/` or `../Helpers/`. Without it the emulator works as before, and its rooms say that the program is missing.

## Regions

A search sends Nakama's matchmaker up to three tickets, one after the other: own region, nearby regions, worldwide. The server's module sets how long each lasts (20 seconds each by default). On a server without the module the emulator writes the same conditions into its tickets, so the regions work there too. A player who chose an open search, or no region, looks worldwide at once, and meets the others when their searches reach that stage.
