# Sonix Player

This is my copy of the sonix player repo (Not forked, the repo's hash is SHA256 oops). The build guides and such are the same as the old repo which you can find [here](https://github.com/Tartarus6/sonix-player/blob/main/README.md)

For the build assuming you have all the deps you need to build for target you do the following:

In `sonix-player`:

```sh
make target -j($nproc)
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
