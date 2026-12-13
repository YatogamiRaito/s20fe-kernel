# Kernel update list

This branch holds the list the **Kernel updates** app (S20 FE One UI 9 ROM) reads:

- `updates.json`: the published kernels, each with the ROMs it supports (`rom_abi_min`/`rom_abi_max`), its download URL
  (a release of this repository), size and SHA-256.
- `updates.json.sig`: ECDSA P-256 / SHA-256 signature of `updates.json`. The app checks it with the public key built into
  the ROM and refuses a list that is older than one it has already seen (`serial`).

The app picks the newest kernel made for the installed ROM, downloads it to `/cache`, checks the SHA-256 and reboots into
the recovery, which installs it from a block map without decrypting `/data`. The zip checks the model, the ROM, the security
patch level and the battery again, backs up the current boot image to `/cache/kupdate/boot.bak` and verifies what it wrote.
If the new kernel panics before the phone has finished booting and been unlocked once, the phone restarts into recovery;
flash `/cache/kupdate/boot.bak` to Boot to go back.

`probe/` holds a test zip that writes no partition (test channel only).
`test/` holds test-channel kernels; `app/` holds versions of the app itself, offered through the list's `app` entry.
