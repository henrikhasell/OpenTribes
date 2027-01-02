builddir    := "build"
shaders     := justfile_directory() / "My Projects/OpenTribes/game/shaders"
gamedata    := env_var_or_default("TRIBES2_DIR", home_directory() + "/.wine/drive_c/Dynamix/Tribes2/GameData")
telnet_ro   := "ro"

default: build

build config="release":
    cmake -S . -B {{builddir}}/{{config}} -G Ninja -DCMAKE_BUILD_TYPE={{capitalize(config)}}
    cmake --build {{builddir}}/{{config}}

install config="release": (build config)
    cp "{{justfile_directory() / builddir / config / "game"}}/OpenTribes" "{{gamedata}}/OpenTribes"
    ln -sfn "{{shaders}}" "{{gamedata}}/shaders"

opentribes config="debug" telnet_port="2323": (install config)
    PYTHONPATH="{{justfile_directory()}}/scripts" \
    python -m launch --telnet-port "{{telnet_port}}" --connect local opentribes

retail telnet_port="2324":
    PYTHONPATH="{{justfile_directory()}}/scripts" \
    python -m launch --telnet-port "{{telnet_port}}" --connect local retail

dedicated telnet_port="2325":
    PYTHONPATH="{{justfile_directory()}}/scripts" \
    python -m launch --telnet-port "{{telnet_port}}" --dedicated opentribes

# Retail and OpenTribes dedicated servers on Firestorm, each with a retail client: up, status, down.
[positional-arguments]
harness *args:
    python3 "{{justfile_directory()}}/scripts/harness.py" "$@"

[positional-arguments]
telnet telnet_port *commands:
    PYTHONPATH="{{justfile_directory()}}/scripts" \
    python -m probe "$@"

# Test the Wireshark dissector: fixtures, the Lua tests, and tshark when installed.
wireshark-test:
    python3 -I tools/wireshark/tests/make_fixtures.py
    lua tools/wireshark/tests/run.lua
    sh tools/wireshark/tests/smoke_tshark.sh
