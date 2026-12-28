# Changes

## 0.1.38

- A waiting search reconnects after 20 seconds without a queue reply. It retains
  the current search so a server that kept the seat can restore it. After two
  replacements, another loss ends the search with `unreachable`.
- A cancelled Direct search can no longer hand off its result to a later
  search. New invitations survive a pending Find or Cancel.
- Games with their own sign-in controls can call `cancelSignIn` through `yg_call`
  to stop a pending standalone browser sign-in. Cancelling leaves an approved
  account signed in.
- Automatic account selection uses this copy's current access during a store
  write. A first read or an expired session still requires the store.
- A host's four-letter `room_code` becomes available with `room_welcomed: true` after
  the server welcomes the host. Hide it again while reconnecting. A friend
  joining by code still sees the code they entered.

- A signed-in host can leave the code to the site. A fresh search for the
  same room by long id requires a new welcome before showing the host code.
- Keep the selected opponent game across Direct retries. Use the longer
  interval when the broker sends both retry fields.
- Unranked searches can use `own_mm_key` alongside `own_mm` to match
  compatible copies. Read a match-page code once with `yg_online_cup_code`.
- An established home-network link survives a dropped room connection.
  A set can finish reporting to its own room if sign-in expires.
  Program hashing stops when the client closes.

See [online play](online/README.md) for the call examples and status fields.
