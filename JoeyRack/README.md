# JoeyRack

JoeyRack is a native Qt desktop app we're working on to keep track of what's in the rack. We can add equipment and label ports on the EX3400 even when the switch isn't plugged in. The labels stay on the computer. To add a cable to the map, we pick the port at each end.

We can compare saved snapshots to see what changed between readings. If a VM shows up as running, that means it was running the last time we checked.

On our build, we use a one-time code to open the Shared folder in Files. The Mullvad check is separate from the Team connection check and doesn't turn the VPN on or off.

## Building on Linux

The inventory works offline. If you're setting up the network features, `app/sites.h` has `example.invalid` URLs for the private Team site, management and public Shared access. Replace those with your own URLs and rebuild.

You'll need Qt 6.4 or newer (Widgets, Network and Test), CMake 3.21 or newer, a C++17 compiler, Python 3 and OpenSSH. Start in `JoeyRack/` with a clean build directory.

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --parallel 3
ctest --test-dir build --output-on-failure
python3 -B -m unittest discover -s tests
./build/JoeyRack
```

If you want a launcher for your Linux account, run `python3 tools/install-linux.py` after the tests pass.
