# Sonix Player

This is my copy of the sonix player repo (Not forked, the repo's hash is SHA256 oops). The build guides and such are the same as the old repo which you can find [here](https://github.com/Tartarus6/sonix-player/blob/main/README.md)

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

You may be asking yourself what the differences are between this and stock sonix-os, and I'll tell you. It's mostly style choices and minor features/improvements.

Firstly, I passed over key parts of sonix-os like the music library and shared utils and fixed bugs and small security issues.

Second, this contains non-stock features/pages. The UI is a touch different, taking theming inspo from the [Rekkod mod](https://github.com/Rekkod-Tree/sonix-player-rekkod-mod), and adding the stats page from [Sonix Visualiser](https://github.com/josephmalam/sonix-visualiser) under More > Stats.

I do plan on adding more stuff in regards to UI in the future, for example I'm currently working on a redo of the library/all-track shuffle feature the music library implements, which I'll push here later. It'll move it to a easier to spot place, and it'll also make the queueing smarter and MUCH more performant (Currently it puts all tracks in the queue which is bad for large libraries perf wise and such)
