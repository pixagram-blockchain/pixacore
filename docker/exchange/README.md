# Running an exchange node with Docker Compose

This directory runs a Pixa node the way an exchange needs one: a single `hived`
holding consensus state plus account history for your own accounts, and an
optional `cli_wallet` daemon for signing. The whole deployment is three files:

| File           | Purpose                                                        |
|----------------|----------------------------------------------------------------|
| `compose.yml`  | services, volumes, ports, health check                         |
| `.env`         | image version, ports, block log source (copy of `.env.example`) |
| `config.ini`   | hived options, above all the accounts whose history to keep    |

Nothing runs on the host except Docker: `docker compose up -d` is the entire
procedure, and a fresh volume bootstraps itself.

## Requirements

- Docker Engine with Compose v2.24 or newer.
- 4 GB of RAM.
- 40 GB of free **local** disk, such as NVMe. The chain is small (in December 2026 the block log was
  about 1 GB) and it only grows. The state file is sparse: 8 GB nominal, far less in use.
- Outbound internet access for the P2P network and the block log download.
  Accepting inbound connections on TCP 2001 helps the network but is optional.

## First start

1. Copy `.env.example` to `.env` and set `HIVED_VERSION` to the release you want.
   Always pin a version; `latest` is deliberately not published because a new
   release may require a replay.
2. Edit `config.ini`: replace `your-exchange` with your account name. Add one
   `account-history-rocksdb-track-account-range` line per account. This must be
   right before the first start, because changing it later means replaying or
   starting over from a fresh snapshot.
3. Start the node and follow its log:

   ```
   docker compose up -d
   docker compose logs -f hived
   ```

The first start bootstraps the node from whichever source `.env` names, and later
starts leave the data alone, so the command never changes:

- **Neither (default).** With both empty the node syncs from genesis over P2P, keeps every block
  and has the history of your accounts from the first block.
- **Block log.** With `BLOCK_LOG_URL` set, the container downloads a block log (one file), replays it
  and fetches the rest from the P2P network. The result is the same.
- **Snapshot.** With `SNAPSHOT_URL` set, the container loads a state snapshot, which has to be made by
  the same hived version. Account history before the snapshot is what the snapshot holds. Without a
  block log the node can't replay, so every upgrade needs a new snapshot. No snapshot of the Pixa
  chain is published.

In every case hived runs with the `config.ini` from this directory.

`docker compose ps` shows the node as `healthy` once its head block is at most
`HIVED_HEALTHCHECK_MAX_BLOCK_AGE` seconds old. Until then it reports `starting`
or `unhealthy`, which is expected while it catches up.

## Using the node

The API listens on the host at `http://127.0.0.1:8091` (JSON-RPC over HTTP) and
`ws://127.0.0.1:8090` (WebSocket). Change `API_BIND_ADDRESS` in `.env` to expose
it on another interface; the API has no rate limiting, so keep it off the
public internet.

```
curl -s --data '{"jsonrpc":"2.0","method":"database_api.get_dynamic_global_properties","id":1}' http://127.0.0.1:8091/
curl -s --data '{"jsonrpc":"2.0","method":"account_history_api.get_account_history","params":{"account":"your-exchange","start":-1,"limit":10},"id":1}' http://127.0.0.1:8091/
```

Only trust results once the node is healthy: a node that is still syncing
answers, but with old data.

## Wallet

Exchanges that build and sign transactions in their own backend with a
library do not need `cli_wallet` at all. Otherwise there are two ways to use it.

**Interactive**, inside the running node's container. The wallet file is kept in
the node's data volume:

```
docker compose exec -it hived /home/hived/bin/cli_wallet --wallet-file=/home/hived/datadir/wallet.json
```

**Daemon mode**, as a JSON-RPC signing service. Set `COMPOSE_PROFILES=wallet` in
`.env` and run `docker compose up -d` again. The daemon listens on the host at
`CLI_WALLET_BIND_ADDRESS:CLI_WALLET_PORT` (default `127.0.0.1:8093`) and accepts
clients from `CLI_WALLET_ALLOW_IP`. Its `wallet.json` lives in the `wallet`
volume, which no other service can see:

```
curl -s --data '{"jsonrpc":"2.0","method":"is_new","params":[],"id":1}' http://127.0.0.1:8093/
docker compose cp wallet.json cli_wallet:/home/hived/datadir/wallet.json
docker compose exec -u root cli_wallet chown hived:users /home/hived/datadir/wallet.json
docker compose restart cli_wallet
```

## Where the data lives

`hived-data` holds the block log, account history, logs and the interactive
wallet's `wallet.json`; `hived-shm` holds the state file. Both are named volumes
managed by Docker, so nothing has to be created or chowned on the host.

To keep a volume on a particular disk, point it at an existing directory in
`compose.yml` (the commented example under `volumes:`). hived runs as UID 1000,
so the directory must be writable by that user: `chown 1000 <dir>`, or add
`HIVED_UID: <owner uid>` to the `hived` service's `environment:` to run hived as
the directory's owner instead.

The state file can live in RAM for a faster replay: bind `hived-shm` to a
directory on a host tmpfs such as `/dev/shm/hived` (allow 10 GB). It survives
container restarts but not a host reboot, after which hived replays from the
block log. Do not use a compose `tmpfs:` mount for it; that is discarded every
time the container is recreated.

## Upgrading

A state file belongs to one hived version, so every upgrade needs one replay of the block log that is already on disk.
Nothing is downloaded again.

1. Set `HIVED_VERSION` in `.env` to the new release and run `docker compose pull`; the old node keeps running meanwhile.
2. Replay with the new version, then start it:

   ```
   docker compose down
   docker compose run --rm -e HIVED_AUTO_REPLAY=0 hived --config=/home/hived/config.ini --force-replay --exit-before-sync
   docker compose up -d
   ```

   Withdrawals and deposits have to wait until `docker compose ps` says `healthy`. To avoid the gap, do the upgrade on a
   second machine and switch over.

The same replay is needed after changing the tracked accounts in `config.ini`. A node that was started from a snapshot alone
has no block log to replay, so it has to sync again. Its data volume also holds the wallet file of the interactive wallet:
save that first.

```
docker compose cp hived:/home/hived/datadir/wallet.json wallet-interactive.json   # if you use the interactive wallet
# now empty SNAPSHOT_URL in .env, or the node loads the old snapshot again
docker compose down
docker volume rm hived-exchange_hived-data hived-exchange_hived-shm
docker compose up -d
docker compose cp wallet-interactive.json hived:/home/hived/datadir/wallet.json
docker compose exec -u root hived chown hived:users /home/hived/datadir/wallet.json
```

Don't use `docker compose down -v` for this: it also deletes the volume `wallet` with the daemon's keys.

### Release 1.32.1 (hardfork 32, 2026-12-31 12:00 UTC)

Upgrade before that time, with the steps above. A node on 1.31.1 stops at the hardfork and then answers with old data: pause
deposits and withdrawals that depend on it until it is upgraded. Going back to 1.31.1 is possible until the hardfork, with
the same steps, and not after it. What an exchange has to change:

- **Credit a withdrawal from savings from `fill_transfer_from_savings_operation`**, and look at its `to`. When 17 witnesses
  restrict the sender, a withdrawal that was on its way to you goes back to the sender.
- **A returned conversion** adds PXS to an account with a new operation, `convert_request_returned_operation` (95). A
  conversion of PXS to PIXA that still waits at the hardfork is not paid in PIXA: its PXS come back this way when its 3.5
  days are over, and not earlier.
- **Your own account** can be restricted too. `database_api.find_accounts` shows it as `transfer_restricted`; every
  transfer out of it is then refused.

See [hf32-conversions-and-witness-lists.md](../../doc/hf32-conversions-and-witness-lists.md).

## Troubleshooting

- `docker compose logs hived` shows hived's output; the same log is written to
  `hived.log` inside the data volume.
- A container that keeps restarting has a startup error in its log, most often a
  mistake in `config.ini`.
- `unhealthy` with `still syncing` in `docker inspect` output is normal until the
  node has caught up. Raise `HIVED_HEALTHCHECK_MAX_BLOCK_AGE` if your monitoring
  is stricter than the network's block interval warrants.
- `Block ... has been pruned` from `get_block` means the node was bootstrapped
  from a snapshot and only holds its head block; use account history calls, or
  bootstrap from a block log if your integration scans blocks.
- `docker compose down -v` deletes the volumes: the block log and **both wallet files with their keys**. Plain
  `docker compose down` keeps them.

## Migrating from the script-based setup

If you ran the node with `run_hived_img.sh` or
`build_and_setup_exchange_instance.sh`, its data directory can be reused: bind
`hived-data` to it as described above (and `hived-shm` to the state directory if
that was separate), and copy your tracked-account lines into `config.ini`. The
`config.ini` that lives inside the old data directory is no longer read.

The scripts left the block log in the split layout that hived now uses by
default. This directory's `config.ini` sets `block-log-split = -1` because the
published block log is a single file; when migrating a split block log, remove
that line.
