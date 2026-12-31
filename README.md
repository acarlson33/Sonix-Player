# Sonix Player

This is my copy of the sonix player repo (Not forked, the repo's hash is SHA256 oops). The build guides and such are the same as the old repo which you can find [here](https://github.com/Tartarus6/sonix-player/blob/main/README.md).

All credit goes to the original creators, I'm just building on their already amazing work!!! Thank you so much!!!

# Building

> Note: The instructions are different for host (Simulator builds) See [Building for Host](#Host).

## Device

For the build assuming you have all the deps you need to build for target you do the following:

In `sonix-player`:

```sh
make target -j$(nproc)
```

After this copy the files to `sonix-packer`

```sh
cp sonix-player ../sonix-packer/ && cp sonix-launch ../sonix-packer/
```

Move to sonix-packer directory:

```sh
cd ../sonix-packer
```

Run shell script to build:

```sh
./sonix_firmware_packer.sh --strip-debug-tools
```

`--strip-debug-tools` not required, but it saves a few MB of storage.

## Host

Run build:

```sh
make host -j$(nproc)
```

Move needed assets for full functionality:

```sh
cp -r ./sonix-packer/assets/R1/usr ./
```

> Note: The above command moves the assets to the current directory, you should run this command wherever the `sonix_player_host` executable is.

Run host:

```sh
./sonix_player_host
```

# Differences

You may be asking yourself what the differences are between this and stock sonix-os, and I'll tell you. It's mostly style choices and minor features/improvements.

Firstly, I passed over key parts of sonix-os like the music library and shared utils and fixed bugs and small security issues.

Second, this contains non-stock features/pages. The UI is a touch different, taking theming inspo from the [Rekkod mod](https://github.com/Rekkod-Tree/sonix-player-rekkod-mod), and adding the stats page from [Sonix Visualiser](https://github.com/josephmalam/sonix-visualiser) under More > Stats.

I do plan on adding more stuff in regards to UI in the future, since the radio merged in 1.3.4, I've set my eyes on major perf improvements by merging and expanding module functionality from open upstream PRs, so you can get more out of the limited specs. 1.3.5 will likely be mostly performance improvements and fixes of that sort.

| This fork                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                  |                                    Stock sonix                                    |
| :------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- | :-------------------------------------------------------------------------------: |
| Stats Page (From [Sonix Visualiser](https://github.com/josephmalam/sonix-visualiser))                                                                                                                                                                                                                                                                                                                                                                                                                                      |                                        No                                         |
| Radio                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                      |                 Partial (Lacks some smart features and bug fixes)                 |
| Waveform Improvements (Mainly fast path, and some light pre-generation/fetching)                                                                                                                                                                                                                                                                                                                                                                                                                                           |                                        No                                         |
| Stability Bug fixes                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                        | Partial (Already relatively stable, this repo just contains additional hardening) |
| Theming Changes (Inspired by [Rekkod](https://github.com/Rekkod-Tree/sonix-player-rekkod-mod))                                                                                                                                                                                                                                                                                                                                                                                                                             |                                        No                                         |
| Additional features/fixes not in upstream sonix (Sonix-os PRs: [253](https://github.com/Tartarus6/sonix-player/pull/253), [220](https://github.com/Tartarus6/sonix-player/pull/220), [214](https://github.com/Tartarus6/sonix-player/pull/214), [184](https://github.com/Tartarus6/sonix-player/pull/184), [178](https://github.com/Tartarus6/sonix-player/pull/178), [177](https://github.com/Tartarus6/sonix-player/pull/177), [167](https://github.com/Tartarus6/sonix-player/pull/167), [162](https://github.com/Tartarus6/sonix-player/pull/162) )                               |                             No (Not merged as of now)                             |
| Favorites Improvements (Import favorites from playlist/file)                                                                                                                                                                                                                                                                                                                                                                                                                                                               |                                        No                                         |
| Touch Improvements (Clicking on a row in settings toggles it on, like android)                                                                                                                                                                                                                                                                                                                                                                                                                                             |                                        No                                         |
| Modules (which disable certain background services), most of this code come from upstream prs: [181](https://github.com/Tartarus6/sonix-player/pull/181), [183](https://github.com/Tartarus6/sonix-player/pull/183), [185](https://github.com/Tartarus6/sonix-player/pull/185), [186](https://github.com/Tartarus6/sonix-player/pull/186), [187](https://github.com/Tartarus6/sonix-player/pull/187), [188](https://github.com/Tartarus6/sonix-player/pull/188), [189](https://github.com/Tartarus6/sonix-player/pull/189) |       No (Not yet merged, stock sonix lacks the disabling of some services)       |
| Async Library management, and image decoding performance improvements |       No        |
| Opus/OGG vorbis radio streams |       No        |
| R1 exclusive battery safety improvements (Via AXP2101) |       No        |

I would recommend **stock sonix** to most people, unless you want any of these bonus features, as I'm the sole maintainer (and user currently), so support may not be the best.

## Screenshots

| Radio Update                                                                                                                       | Appearance/Customization updates (Coming in 1.4) |
| :--------------------------------------------------------------------------------------------------------------------------------- | :--------------------------------------------------------------------------------------------------------------------------------- |
| <img width="476" height="800" alt="image" src="https://github.com/user-attachments/assets/81e89477-1fbd-4378-8cb8-f56a61f919ec" /> |<img width="472" height="792" alt="image" src="https://github.com/user-attachments/assets/8c6419d9-1e3c-41de-8605-9d7cc7fb5f40" /> |
| |<img width="472" height="792" alt="image" src="https://github.com/user-attachments/assets/79c925a3-0e66-4f75-8193-8d9b808a4ef6" />|

