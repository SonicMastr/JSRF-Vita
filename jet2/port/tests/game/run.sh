#!/usr/bin/env bash
# Builds and runs the PC tests of the port's game-code changes: the rewrites of jet2/port/game/game_patches.py and the
# NEON loops of jet2/port/engine/GameLoops.cpp. Run in WSL:  bash jet2/port/tests/game/run.sh
set -eu

tests_dir="$(cd "$(dirname "$0")" && pwd)"
repo="$(cd "$tests_dir/../../../.." && pwd)"
doctest="$repo/external/doctest/doctest"
# The worktree's own ignored build folder: a folder in /tmp would be shared by every worktree, and two of them
# testing at once could run each other's binaries. Nothing in it is ever deleted by this script.
out="$repo/build/jet2-game-tests"
mkdir -p "$out"

PYTHONDONTWRITEBYTECODE=1 python3 "$tests_dir/test_game_patches.py"
PYTHONDONTWRITEBYTECODE=1 python3 "$tests_dir/test_m44_maths.py"
PYTHONDONTWRITEBYTECODE=1 python3 "$tests_dir/test_walk_order.py"
PYTHONDONTWRITEBYTECODE=1 python3 "$tests_dir/test_track_segment.py"
PYTHONDONTWRITEBYTECODE=1 python3 "$tests_dir/test_car_contact.py"
PYTHONDONTWRITEBYTECODE=1 python3 "$tests_dir/test_pose_model.py"
PYTHONDONTWRITEBYTECODE=1 python3 "$tests_dir/test_collider_pairs.py"
PYTHONDONTWRITEBYTECODE=1 python3 "$tests_dir/test_people.py"
PYTHONDONTWRITEBYTECODE=1 python3 "$tests_dir/test_bone_palette.py"
PYTHONDONTWRITEBYTECODE=1 python3 "$tests_dir/test_bone_walk.py"
PYTHONDONTWRITEBYTECODE=1 python3 "$tests_dir/test_place.py"
PYTHONDONTWRITEBYTECODE=1 python3 "$tests_dir/test_stage_material.py"
PYTHONDONTWRITEBYTECODE=1 python3 "$tests_dir/test_object_walks.py"
PYTHONDONTWRITEBYTECODE=1 python3 "$tests_dir/test_mesh_draw.py"
PYTHONDONTWRITEBYTECODE=1 python3 "$tests_dir/test_stage_list.py"
PYTHONDONTWRITEBYTECODE=1 python3 "$tests_dir/test_collision_far.py"
PYTHONDONTWRITEBYTECODE=1 python3 "$tests_dir/test_particle_batch.py"
PYTHONDONTWRITEBYTECODE=1 python3 "$tests_dir/test_file_reads.py"
PYTHONDONTWRITEBYTECODE=1 python3 "$tests_dir/test_player_language.py"

# -U__x86_64__: GameLoops.cpp and engine.h take their ARM branches, over the shim
g++ -std=c++17 -O2 -Wall -Wextra -Werror -U__x86_64__ -I "$tests_dir/neon_shim" -c \
    "$repo/jet2/port/engine/GameLoops.cpp" -o "$out/GameLoops.o"
g++ -std=c++17 -O2 -Wall -Wextra -Werror -I "$doctest" -c "$tests_dir/test_walk_ahead.cpp" -o "$out/walk_ahead.o"
# the call engine's transpose of a skeleton's constants, its NEON branch over the shim
g++ -std=c++17 -O2 -Wall -Wextra -Werror -D__ARM_NEON -I "$tests_dir/neon_shim" -I "$doctest" -c \
    "$tests_dir/test_bone_transpose.cpp" -o "$out/bone_transpose.o"
# one draw for a particle system (game/particle_batch.h)
g++ -std=c++17 -O2 -Wall -Wextra -Werror -I "$doctest" -c "$tests_dir/test_particle_batch.cpp" -o "$out/particle_batch.o"
# a mesh's box against the view volume (engine/view_box.h), its NEON form over the shim
g++ -std=c++17 -O2 -ffp-contract=off -Wall -Wextra -Werror -I "$tests_dir/neon_shim" -I "$doctest" -c \
    "$tests_dir/test_view_box.cpp" -o "$out/view_box.o"
# the boxes of the stage models' meshes (game/mesh_boxes.h), made at load and kept by model
g++ -std=c++17 -O2 -Wall -Wextra -Werror -I "$doctest" -c "$tests_dir/test_mesh_boxes.cpp" -o "$out/mesh_boxes.o"
# the Vita's button names in a menu's line (game/button_names.h)
g++ -std=c++17 -O2 -Wall -Wextra -Werror -I "$doctest" -c "$tests_dir/test_button_names.cpp" -o "$out/button_names.o"
# the game's language for the Vita's (host/player_language.h)
g++ -std=c++17 -O2 -Wall -Wextra -Werror -I "$doctest" -c "$tests_dir/test_player_language.cpp" -o "$out/player_language.o"
# the Vita's buttons in the HUD's sprite sheet (game/button_pictures.h)
g++ -std=c++17 -O2 -Wall -Wextra -Werror -I "$doctest" -c "$tests_dir/test_button_pictures.cpp" -o "$out/button_pictures.o"
# the same buttons as files, which PrepareGame puts into the game files (buttons/)
g++ -std=c++17 -O2 -Wall -Wextra -Werror "$tests_dir/print_buttons.cpp" -o "$out/print_buttons"
PYTHONDONTWRITEBYTECODE=1 python3 "$tests_dir/test_button_files.py" "$out/print_buttons"
g++ -std=c++17 -O2 -Wall -Wextra -Werror -I "$doctest" -DDOCTEST_CONFIG_IMPLEMENT_WITH_MAIN \
    "$tests_dir/test_game_loops.cpp" "$out/GameLoops.o" "$out/walk_ahead.o" "$out/bone_transpose.o" \
    "$out/particle_batch.o" "$out/view_box.o" "$out/mesh_boxes.o" "$out/button_names.o" "$out/player_language.o" \
    "$out/button_pictures.o" \
    "$repo/jet2/port/game/button_names.cpp" -o "$out/tests"
"$out/tests"
