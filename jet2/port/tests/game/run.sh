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
PYTHONDONTWRITEBYTECODE=1 python3 "$tests_dir/test_track_end.py"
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
PYTHONDONTWRITEBYTECODE=1 python3 "$tests_dir/test_triangle_boxes.py"
PYTHONDONTWRITEBYTECODE=1 python3 "$tests_dir/test_region_boxes.py"
PYTHONDONTWRITEBYTECODE=1 python3 "$tests_dir/test_particle_batch.py"
PYTHONDONTWRITEBYTECODE=1 python3 "$tests_dir/test_pickup_repeat.py"
PYTHONDONTWRITEBYTECODE=1 python3 "$tests_dir/test_file_reads.py"
PYTHONDONTWRITEBYTECODE=1 python3 "$tests_dir/test_effect_files.py"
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
# which pickups are played again (game/pickup_repeat.h)
g++ -std=c++17 -O2 -Wall -Wextra -Werror -I "$doctest" -c "$tests_dir/test_pickup_repeat.cpp" -o "$out/pickup_repeat.o"
# a material's colours packed in NEON (game/colour_pack.h), over the shim
g++ -std=c++17 -O2 -ffp-contract=off -Wall -Wextra -Werror -I "$tests_dir/neon_shim" -I "$doctest" -c \
    "$tests_dir/test_colour_pack.cpp" -o "$out/colour_pack.o"
# the matrix stack's NEON form, over the shim, beside its SSE form (which asm_diff holds to the assembly): one unit
# compiled twice, its namespaces renamed so that neither takes the other's inline functions
matrix_flags=(-std=c++17 -O2 -ffp-contract=off -w -D__fastcall= -DJET2_ENGINE_TEST -I "$tests_dir/bone_stubs"
    -I "$repo/jet2/port/engine")
g++ "${matrix_flags[@]}" -Dengine=engine_sse -Dengine_under_test=sse_form -c \
    "$repo/jet2/port/engine/MatrixStack.cpp" -o "$out/matrix_sse.o"
# (-fpermissive: without __x86_64__ uintptr_t has 32 bits, enough for the strides it holds)
g++ "${matrix_flags[@]}" -U__x86_64__ -fpermissive -I "$tests_dir/neon_shim" -Dengine_under_test=neon_form -c \
    "$repo/jet2/port/engine/MatrixStack.cpp" -o "$out/matrix_neon.o"
g++ -std=c++17 -O2 -ffp-contract=off -Wall -Wextra -Werror -D__fastcall= -I "$tests_dir/neon_shim" \
    -I "$tests_dir/bone_stubs" "$tests_dir/test_matrix_lanes.cpp" "$out/matrix_sse.o" "$out/matrix_neon.o" \
    -o "$out/matrix_lanes"
"$out/matrix_lanes"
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
    "$out/particle_batch.o" "$out/pickup_repeat.o" "$out/colour_pack.o" "$out/view_box.o" "$out/mesh_boxes.o" \
    "$out/button_names.o" "$out/player_language.o" \
    "$out/button_pictures.o" \
    "$repo/jet2/port/game/button_names.cpp" -o "$out/tests"
"$out/tests"
