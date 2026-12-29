# Pixagram

Pixagram is the blockchain behind [pixagram.com](https://pixagram.com), a fork of [Hive](https://hive.io).
This repository holds its node software, `hived`, and the `cli_wallet`.

- Mainnet RPC: https://api.pixagram.com
- Docs: https://pixa.org

## Run a node

| You want | Use |
|---|---|
| A witness (block producer) | [pixagram-blockchain/pixa-node-witness](https://github.com/pixagram-blockchain/pixa-node-witness) |
| A public API node | [pixagram-blockchain/pixa-node-api](https://github.com/pixagram-blockchain/pixa-node-api) |
| A witness price feed | [pixagram-blockchain/bigmac-feed](https://github.com/pixagram-blockchain/bigmac-feed) |

Docker images are published as `pixarex/pixacore:<version>`, for example `pixarex/pixacore:1.32.1`:
the image is named after this repository (up to 1.30.1 it was published as `pixadock/pixagram`).
The `mainnet` tag follows the current mainnet release.

To join the network with your own config, add a seed node to `config.ini`:

```ini
p2p-seed-node = api.pixagram.com:2001
```

## Build

```bash
git clone --recursive https://github.com/pixagram-blockchain/pixacore.git
cd pixacore
docker build --target=instance -t pixagram:local .
```

For native builds on Ubuntu 24.04 see [doc/building.md](doc/building.md).

## CLI wallet

The image includes `/home/hived/bin/cli_wallet`, which defaults to the Pixagram chain ID:

```bash
docker run --rm -it -v "$PWD/wallet:/wallet" -w /wallet \
  --entrypoint /home/hived/bin/cli_wallet pixarex/pixacore:1.32.1 -o
```

`-o` runs it offline, to make keys. It cannot sign a transaction offline. To sign and broadcast, point it
at a node that has the plugin `wallet_bridge_api`, with `--server-rpc-endpoint=ws://<node>:<port>`.

## License

Based on Hive and Steem. Provided as is, without warranty. See [LICENSE.md](LICENSE.md).
