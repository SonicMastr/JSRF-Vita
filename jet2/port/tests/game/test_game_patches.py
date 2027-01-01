"""jet2/port/game/game_patches.py's edits: the texture-change rewrite on sample text shaped like the game's draw code,
the gamma ramp edit on the clone's file, and the late-tick edits on the game's files as the shadow tree has them."""
import functools
import os
import re
import runpy
import sys
import types
import unittest
from pathlib import Path

PORT = Path(__file__).resolve().parents[2]
PATCHES = runpy.run_path(str(PORT / 'game' / 'game_patches.py'))
once = PATCHES['ask_for_texture_once']

JET2 = Path(os.environ.get('JET2', '/mnt/c/Users/jaylo/jsrf-ref/Jet2'))
# the game file the build compiles: Jet2's overlay over the decompiled one
ACTMAN = JET2 / 'src' / 'JSRF' / 'Event' / 'ActMan.cpp'


@functools.lru_cache(maxsize=None)
def shadow_text(rel):
    """<rel> of the game as the shadow tree has it: Jet2's text after the build's own rewrite (build/shadow.py) and
    every patch list's edits, each anchor found as often as its entry says. Nothing is written."""
    sys.dont_write_bytecode = True   # the clone's scripts are loaded, and the clone is only read
    sys.path.insert(0, str(PORT / 'build'))
    import edits
    import shadow
    from jet2_scripts import load_jet2_build
    paths = types.SimpleNamespace(jet2=JET2)
    build = load_jet2_build(paths)
    wanted, fixes = shadow.selected_edits(build, paths)
    rewrite = shadow.make_rewrite(build)
    overlay = JET2 / 'src' / rel
    source = overlay if overlay.is_file() else JET2 / 'Jet2Decomp' / 'src' / rel
    text = rewrite(rel, source.read_bytes().decode('latin-1'), {} if overlay.is_file() else wanted, fixes)
    for name, old, new, count, why in edits.PORT_EDITS:
        if name == rel:
            found = text.count(old)
            if found != count:
                raise AssertionError(f'{rel}: {found} of the {count} places for: {why}')
            text = text.replace(old, new)
    return text


def function_text(text, signature):
    """One function, from its signature to the brace that closes it at the start of a line."""
    start = text.index(signature)
    return text[start:text.index('\n}', start) + 2]


def guards_of(function, statement):
    """For each place of a statement in a function: its own line and the line that opens the block it is in."""
    found = []
    at = function.find(statement)
    while at >= 0:
        line = function[function.rfind('\n', 0, at) + 1:at]
        depth, brace = 0, at
        while brace > 0:
            brace -= 1
            if function[brace] == '}':
                depth += 1
            elif function[brace] == '{':
                if depth == 0:
                    break
                depth -= 1
        opening = function[function.rfind('\n', 0, brace) + 1:brace]
        found.append((line, opening))
        at = function.find(statement, at + 1)
    return found


INCLUDE = f'#include "{(PORT / "device" / "late_ticks.h").as_posix()}"'

# The game files whose SeenFrameEnd moves a "drawn in the last 60 Hz frame" flag.
SEEN_FILES = ['JSRF/Actor/CBouncingStageObjects.cpp', 'JSRF/Actor/CKnockableObject.cpp',
              'JSRF/Actor/CSwingDoors_MAYBE.cpp', 'JSRF/Stage/CAnimatedStageObject.cpp',
              'JSRF/Stage/CFlyingModel.cpp', 'JSRF/Stage/CMotionStageObject.cpp',
              'JSRF/Stage/CMotionStageObjects.cpp', 'JSRF/Stage/CStageHitObject.cpp']

# The steps that clear a flag a draw sets: (file, function, the statement that clears, how often the function has it).
CLEARS = [
    ('JSRF/Player/CPlayer.cpp', 'void PickupList::Exec1Default()', 'this->allocatedPickups[i].drawn = FALSE;', 1),
    ('JSRF/Player/CPlayer.cpp', 'void CSpawnedGraffitiSoul::Exec1Default()', 'this->inView = FALSE;', 1),
    ('JSRF/Player/CPlayer.cpp', 'void CCollectible::Exec1Default()', 'this->inView = FALSE;', 1),
    ('JSRF/Effect/CClothStageObject.cpp', 'void CClothStageObject::Exec1Default()', 'this->drawn = 0;', 1),
    ('JSRF/Effect/CClothStageObject.cpp', 'void CClothStageObject::Exec1Default()', 'this->visible = 0;', 1),
    ('JSRF/Effect/CStageHitEffect.cpp', 'void CStageHitEffect::Exec1Default()', 'this->drawn = 0;', 1),
    ('JSRF/Effect/CStageHitEffect.cpp', 'void CStageHitEffect::Exec1Default()', 'this->visible = 0;', 1),
    ('JSRF/Stage/CStageParentObject.cpp', 'void CStageParentObject::Exec1Default()', 'this->drawn = 0;', 1),
    ('JSRF/Stage/CStageParentObject.cpp', 'void CStageParentObject::Exec1Default()', 'this->visible = 0;', 1),
    ('JSRF/Effect/ShardsUpdate.cpp', 'void CShards::Exec1Default()', 'this->objects[i].regionVisible = 0;', 1),
    ('JSRF/Effect/ShardsUpdate.cpp', 'void CShards::Exec1Default()', 'this->objects[i].inView_MAYBE = 0;', 1),
    ('JSRF/Effect/SparksUpdate.cpp', 'void CSparks::Exec1Default()', 'this->objects[i].drawn_MAYBE = 0;', 2),
    ('JSRF/Effect/SparksUpdate.cpp', 'void CSparks::Exec1Default()', 'this->objects[i].regionVisible = 0;', 2),
    ('JSRF/Effect/SparksUpdate.cpp', 'void CSparks::Exec1Default()', 'this->objects[i].inView_MAYBE = 0;', 1),
    ('JSRF/Stage/FallingStageObjectsExec.cpp', 'void CFallingStageObjects::Exec1Default()',
     'this->objects[i].drawn_MAYBE = 0;', 2),
    ('JSRF/Stage/FallingStageObjectsExec.cpp', 'void CFallingStageObjects::Exec1Default()',
     'this->objects[i].regionVisible = 0;', 2),
    ('JSRF/Stage/FallingStageObjectsExec.cpp', 'void CFallingStageObjects::Exec1Default()',
     'this->objects[i].inView_MAYBE = 0;', 1),
    ('JSRF/Effect/CParticleSystem.cpp', 'void CParticleSystem::Exec0Default()', 'this->drawnSinceUpdate = 0;', 1),
]

CHANGE = ('\t\tif (g_texIndexPerStage[0] != slots->getTexIndex(part->name)) {\n'
          '\t\t\tg_texIndexPerStage[0] = slots->getTexIndex(part->name);\n'
          '\t\t\tg_pMGameGLInterface->setTextureByIndex(0, slots->getTexIndex(part->name));\n'
          '\t\t}\n')

CHANGE = ('\t\tif (g_texIndexPerStage[0] != slots->getTexIndex(part->name)) {\n'
          '\t\t\tg_texIndexPerStage[0] = slots->getTexIndex(part->name);\n'
          '\t\t\tg_pMGameGLInterface->setTextureByIndex(0, slots->getTexIndex(part->name));\n'
          '\t\t}\n')


class TextureOnce(unittest.TestCase):
    def test_the_index_is_asked_once_and_used_three_times(self):
        text, count = once('before\n' + CHANGE + 'after\n')
        self.assertEqual(count, 1)
        self.assertEqual(text.count('slots->getTexIndex(part->name)'), 1)
        self.assertIn('const int jet2_texture = slots->getTexIndex(part->name);', text)
        self.assertIn('if (g_texIndexPerStage[0] != jet2_texture) {', text)
        self.assertIn('setTextureByIndex(0, jet2_texture);', text)
        self.assertTrue(text.startswith('before\n\t\t{\n') and text.endswith('}\nafter\n'))

    def test_a_plain_variable_is_left_alone(self):
        plain = CHANGE.replace('slots->getTexIndex(part->name)', 'index')
        self.assertEqual(once(plain), (plain, 0))

    def test_a_change_with_an_else_is_left_alone(self):
        branched = CHANGE + '\t\telse {\n\t\t}\n'
        self.assertEqual(once(branched), (branched, 0))

    def test_the_stores_must_be_of_what_was_compared(self):
        other = CHANGE.replace('g_texIndexPerStage[0] = slots->getTexIndex(part->name)',
                               'g_texIndexPerStage[0] = slots->getTexIndex(other->name)')
        self.assertEqual(once(other), (other, 0))


@unittest.skipUnless(ACTMAN.is_file(), 'no Jet2 clone')
class GammaRamp(unittest.TestCase):
    def test_the_vita_build_leaves_the_ramp_out_of_the_tick(self):
        text = ACTMAN.read_text(encoding='latin-1')   # universal newlines: LF, as in the shadow tree
        edits = [edit for edit in PATCHES['GAME_EDITS']
                 if edit[0] == 'JSRF/Event/ActMan.cpp' and edit[1] == PATCHES['GAMMA_RAMP']]
        self.assertEqual(len(edits), 1)
        _, old, new, count, _ = edits[0]
        self.assertEqual((text.count(old), count), (1, 1))
        before, rest = text.replace(old, new).split('#ifndef __vita__\n', 1)
        guarded, after = rest.split('#endif\n', 1)
        self.assertEqual(guarded, old)
        for call in ('setGammaRampChannel(', 'commitGammaRamp()'):
            self.assertIn(call, guarded)
            self.assertNotIn(call, before + after)


@unittest.skipUnless(ACTMAN.is_file(), 'no Jet2 clone')
class LateTicks(unittest.TestCase):
    """device/late_ticks.h: the steps of a late, undrawn tick leave the flags the draws set."""

    def test_a_frames_end_is_the_rule_of_late_ticks_in_each_file(self):
        for rel in SEEN_FILES:
            with self.subTest(rel):
                text = shadow_text(rel)
                self.assertEqual(text.count(INCLUDE), 1)
                self.assertEqual(text.count('if (g_frame) *flag = jet2_flag_frame_end(*flag);'), 1)
                self.assertNotIn('(*flag & 1) ? 2 : 0', text)

    def test_a_step_clears_its_draws_flags_only_when_they_are_not_kept(self):
        for rel, signature, statement, times in CLEARS:
            with self.subTest(f'{signature} {statement}'):
                text = shadow_text(rel)
                self.assertEqual(text.count(INCLUDE), 1)
                guards = guards_of(function_text(text, signature), statement)
                self.assertEqual(len(guards), times)
                for line, opening in guards:
                    self.assertIn('!jet2_flags_kept()', line + opening)

    def test_the_update_says_that_the_tick_is_late_before_its_actions(self):
        text = shadow_text('JSRF/Event/ActMan.cpp')
        self.assertEqual(text.count(INCLUDE), 1)
        idle = function_text(text, 'void CActMan::IdleSub()')
        begins = 'jet2_late_tick_begins(skip && !s_hidden && this->m_DrawMode == eDRAWMODE_YES, g_tickRate == 60);'
        self.assertEqual(text.count('jet2_late_tick_begins('), 1)
        self.assertLess(idle.index('BOOL skip = HostSkipDraw()'), idle.index(begins))
        self.assertLess(idle.index('if (g_tick60) s_hidden = FALSE;'), idle.index(begins))
        self.assertLess(idle.index(begins), idle.index('this->ActionExec();'))

    def test_a_frame_the_game_would_not_draw_keeps_nothing(self):
        text = shadow_text('JSRF/Event/ActMan.cpp')
        self.assertIn('jet2_late_tick_hidden();', function_text(text, 'void CActMan::DrawSkip()'))
        self.assertIn('if (Mode != eDRAWMODE_YES) jet2_late_tick_draws_nothing();',
                      function_text(text, 'void CActMan::SetDrawMode(eDRAWMODE Mode)'))


@unittest.skipUnless(ACTMAN.is_file(), 'no Jet2 clone')
class DiscHud(unittest.TestCase):
    """Play shows the HUD the disc's game shows: what Jet2 adds to it is not drawn."""

    def test_no_number_stands_beside_the_speed_bar(self):
        self.assertNotIn('SpeedText();', function_text(shadow_text('JSRF/Event/ActMan.cpp'), 'void CActMan::draw()'))

    def test_the_bar_itself_is_still_drawn(self):
        bar = function_text(shadow_text('JSRF/Hud/FillBar.cpp'), 'void CFillBar::DrawListDefault(unsigned phase)')
        self.assertIn('this->outline->DrawQuads(state);', bar)
        self.assertIn('this->quad->DrawQuads(state);', bar)


def window_text():
    """host/window.cpp with the build's edits."""
    shadow_text('JSRF/Event/ActMan.cpp')   # puts the build's folder on the path
    import edits
    text = (JET2 / 'host' / 'window.cpp').read_text(encoding='latin-1')
    for name, old, new, count, why in edits.HOST_EDITS:
        if name == 'window.cpp':
            if text.count(old) != count:
                raise AssertionError(f'window.cpp: {text.count(old)} of the {count} places for: {why}')
            text = text.replace(old, new)
    return text


@unittest.skipUnless(ACTMAN.is_file(), 'no Jet2 clone')
class Menus(unittest.TestCase):
    """The settings menu has Jet2's rows but those that mean nothing on a Vita, within the Vita's limits and at the
    port's defaults, and the buttons are the Vita's (game/menu_patches.py)."""

    def test_the_settings_menu_has_the_rows_that_a_vita_can_use(self):
        text = shadow_text('JSRF/Menu/PauseSettings.cpp')
        rows = int(re.search(r'\bROWS = (\d+),', text).group(1))
        order = re.search(r'static const int s_order\[ROWS\] = \{([^}]*)\};', text).group(1)
        items = [' '.join(item.split()) for item in order.split(',')]
        self.assertEqual(rows, 15)
        self.assertEqual(len(items), rows)
        self.assertEqual(len(set(items)), rows)
        for item, name in (('GRAPHICS + 15', 'custom music'), ('5', 'fullscreen'), ('GRAPHICS + 0', 'update rate'),
                           ('GRAPHICS + 8', 'vsync'), ('GRAPHICS + 9', 'HDR'),
                           ('HDR_WHITE', 'HDR brightness'), ('HDR_PEAK', 'HDR peak'),
                           ('GRAPHICS + 17', 'HDR HUD brightness'), ('MOUSE_SENS', 'mouse sensitivity'),
                           ('GRAPHICS + 5', 'anisotropic filtering')):
            self.assertNotIn(item, items, name)
        self.assertEqual(items[0], 'GRAPHICS + 11', 'freelook')
        # each group begins at its first row: the sound output, the resolution, the draw distance
        self.assertIn('AUDIO = 5, DISPLAY = 9, QUALITY = 11,', text)
        self.assertEqual([items[5], items[9], items[11]], ['GRAPHICS + 14', '4', 'GRAPHICS + 6'])

    def test_the_settings_start_at_the_ports_defaults(self):
        read = function_text(window_text(), 'static void ReadOptions()')
        for default in ('g_options.logic = 60;', 'g_options.freeLook = false;', 'g_options.customMusic = 0;',
                        'g_options.vsync = true;'):
            self.assertLess(0, read.index(default))
            self.assertLess(read.index(default), read.index('fopen(IniPath(), "r")'))

    def test_the_music_shuffle_is_the_saves(self):
        shuffle = function_text(shadow_text('JSRF/Files/SaveData.cpp'), 'DWORD CSaveData::GetMusicShuffle()')
        self.assertIn('\treturn mode <= 2 ? mode : 0;', shuffle)

    def test_a_settings_file_changes_no_update_rate(self):
        read = function_text(window_text(), 'static void ReadOptions()')
        self.assertIn('else if (!strcmp(line, "logic")) g_options.logic = 60;', read)

    def test_the_render_scale_stops_at_100(self):
        text = window_text()
        self.assertIn('static const int s_scales[] = { 50, 75, 100 };', text)
        read = function_text(text, 'static void ReadOptions()')
        self.assertIn('g_options.renderScale = std::clamp(g_options.renderScale, 50, 100);', read)

    def test_anti_aliasing_is_off_or_2x_and_starts_off(self):
        text = window_text()
        self.assertIn('static const int s_samples[] = { 1, 2 };', text)
        read = function_text(text, 'static void ReadOptions()')
        file = read.index('fopen(IniPath(), "r")')
        self.assertLess(read.index('\tg_options.msaa = 1;'), file)
        self.assertLess(file, read.index('\tg_options.msaa = g_options.msaa >= 2 ? 2 : 1;'))

    def test_an_old_settings_file_changes_no_texture_filter(self):
        read = function_text(window_text(), 'static void ReadOptions()')
        self.assertLess(read.index('fopen(IniPath(), "r")'), read.index('\tg_options.anisotropy = 16;'))

    def test_the_button_pictures_are_changed_before_a_texture_is_loaded(self):
        parse = function_text(shadow_text('JSRF/Core/CTextureSlots.cpp'), 'DWORD CTextureSlots::ParseTexture(void * texData)')
        order = ('desc.flags = record->flags;', 'jet2_button_pictures(key, desc.dimensions, desc.flags, desc.data);',
                 'desc.flags |= 0x1000000;', 'g_pMGameGLInterface->LoadTexture(slot, &desc);')
        places = [parse.index(text) for text in order]
        self.assertEqual(places, sorted(places))

    def test_the_hints_name_the_vitas_buttons(self):
        text = shadow_text('JSRF/Menu/PauseSettings.cpp')
        for hint in ('key ? key : "Triangle"', 'key ? key : "Square"', 'Triangle/Circle Close'):
            self.assertEqual(text.count(hint), 1, hint)

    def test_every_line_drawn_or_measured_gets_the_vitas_names(self):
        names = function_text(shadow_text('JSRF/Menu/MenuKeys.cpp'), 'char * MenuKeyText(char * text)')
        self.assertIn('return jet2_button_names(text);', names)
        self.assertEqual(shadow_text('JSRF/Hud/TextGlyphs.cpp').count('= MenuKeyText('), 3)

    def test_a_box_of_speech_copies_the_named_text(self):
        box = function_text(shadow_text('JSRF/Hud/CTextBox.cpp'), 'CTextBox::CTextBox(CActBase * lpParent,')
        named = box.index('text = jet2_speech_button_names(text, &length);')
        self.assertLess(box.index('UINT length = printableStrLen(text);'), named)
        self.assertLess(named, box.index('operator new(length)'))


@unittest.skipUnless((JET2 / 'src' / 'JSRF').is_dir(), 'no Jet2 clone')
class BoostQuad(unittest.TestCase):
    def test_a_frame_of_a_boost_writes_its_quad_and_makes_no_buffer(self):
        text = shadow_text('JSRF/Event/PlayerCameraModes.cpp')
        # made with the camera, let go with it, and written in between
        self.assertEqual(text.count('this->quadList->MakeEntryFromMesh(0x202, &this->quadMesh, 0);'), 1)
        self.assertEqual(text.count('this->quadList->FreeEntry(this->quadEntry);'), 1)
        lock = text.index('this->quadList->LockVertices(this->quadEntry, &quadData, NULL, NULL)')
        self.assertLess(text.index('g_boostQuadVertices[3].v0 = 1.0f - this->boostFade;'), lock)
        self.assertLess(lock, text.index('this->quadList->DrawBufferEntry(this->quadEntry);'))


    def test_a_boosts_two_quads_are_one_draw_where_the_renderer_can(self):
        draw = function_text(shadow_text('JSRF/Event/PlayerCameraModes.cpp'),
                             'void PlayerCamera::DrawListDefault(unsigned phase) {')
        # asked where the first quad is due, in one view of the whole screen only (split screen keeps the two)
        ask = draw.index('oneBoost = HostBoostCheck();')
        self.assertIn('int oneBoost = -1;', draw[:ask])
        view = draw.rfind('if (', 0, ask)
        for side in ('x1 == 0', 'y1 == 0', 'x2 == 640', 'y2 == 480'):
            self.assertIn('this->m_Viewport.' + side, draw[view:ask])
        # and with nothing on the last two texture stages, which HostBoostCheck cannot see
        self.assertIn('g_texIndexPerStage[2] == -1 && g_texIndexPerStage[3] == -1', draw[view:ask])
        self.assertLess(draw.index('if (this->boostFrame != 1) {', view - 300), ask)
        # in place of the first draw: the transform it loads; in place of the second: the draw, its stream and shader
        first = draw.index('this->quadList->DrawBufferEntry(this->quadEntry);')
        self.assertLess(draw.index('setTransform(6, (D3DMATRIX *)-1);'), first)
        one = draw.index('HostBoostPicture(')
        second = draw.index('this->quadDrawer_MAYBE->DrawQuad(g_boostBlendVertices, 0);')
        self.assertLess(first, one)
        self.assertLess(one, second)
        self.assertLess(draw.index('g_boostBlendVertices[3].colour = this->boostAlpha'), one)
        branch = draw[one:second]
        for part in ('this->boostFade, this->boostAlpha, g_boostBumpMatrix, this->quadDrawer_MAYBE->depth, oneBoost',
                     'this->quadDrawer_MAYBE->buffer->SetStreamSource(0);',
                     'this->quadDrawer_MAYBE->buffer->SelectVertexShader();', '} else {'):
            self.assertIn(part, branch)
        # the textures in the order HostBoostPicture takes them: the bump map, the small picture, the scene's
        self.assertLess(branch.index('this->miscFile'), branch.index('this->boostTexture1'))
        self.assertLess(branch.index('this->boostTexture1'), branch.index('this->boostTexture0'))

    def test_a_boosts_scene_is_drawn_in_the_rows_the_screen_shows(self):
        text = shadow_text('JSRF/Event/PlayerCameraModes.cpp')
        draw = function_text(text, 'void PlayerCamera::DrawListDefault(unsigned phase) {')
        self.assertIn('static D3DRECT shown = { 0, 64, 512, 448 };', draw)
        # cleared whole first, then the view
        self.assertLess(draw.index('g_lpActMan->ClearScreen();'), draw.index('setViewport(&shown);'))
        self.assertNotIn('setViewport(NULL)', draw)
        # the rows are the ones the picture's quad shows (its v is in texels of the 512x512 texture)
        for corner in ('0xFFFFFFFF, 0.0f, 0.0f, 64.0f }', '0xFFFFFFFF, 0.0f, 512.0f, 448.0f }'):
            self.assertIn(corner, text)


@unittest.skipUnless(ACTMAN.is_file(), 'no Jet2 clone')
class StageObjectArrays(unittest.TestCase):
    """The walks of the bouncing and falling objects ask for the object four places on before they read this one."""

    LOOP = '\tfor (UINT i = 0; i < this->count; i++) {\n'
    WALKS = [('JSRF/Actor/CBouncingStageObjects.cpp', 'CBouncingStageObjects'),
             ('JSRF/Stage/FallingStageObjectsExec.cpp', 'CFallingStageObjects')]

    def test_each_walk_asks_ahead_first(self):
        for rel, name in self.WALKS:
            text = shadow_text(rel)
            for walk in ('Exec0Default()', 'Exec1Default()', 'DrawListDefault(unsigned phase)'):
                with self.subTest(name=name, walk=walk):
                    body = function_text(text, f'void {name}::{walk} {{')
                    first = body.split(self.LOOP, 1)[1].splitlines()[0]
                    self.assertRegex(first, r'^\t\tjet2_ask<[0-9, ]+>\(this->objects \+ i \+ 4\);')


@unittest.skipUnless(ACTMAN.is_file(), 'no Jet2 clone')
class StageChildren(unittest.TestCase):
    """The stage's child objects keep a trail of their own, which the root of the action tree restarts."""

    def test_each_step_meets_its_trail_and_the_root_restarts_it(self):
        children = shadow_text('JSRF/Stage/CStageChildObject.cpp')
        tree = shadow_text('JSRF/Event/Action.cpp')
        for step in ('0', '1'):
            with self.subTest(step=step):
                body = function_text(children, f'void CStageChildObject::Exec{step}Default() {{')
                self.assertIn(f'jet2_child{step}_walk.meet(this);', body.splitlines()[1])
                root = function_text(tree, f'void CActBase::recursiveExec{step}Default() {{').splitlines()[1]
                self.assertIn('if (this->m_lpParent == NULL)', root)
                self.assertIn(f'jet2_exec{step}_walk.start(), jet2_child{step}_walk.start();', root)


@unittest.skipUnless(ACTMAN.is_file(), 'no Jet2 clone')
class StageTriangles(unittest.TestCase):
    def test_a_models_triangles_are_asked_for_before_its_vertices_are_transformed(self):
        body = function_text(shadow_text('JSRF/Stage/CSysColiManager.cpp'), 'void CSysColiManager::RunQueries() {')
        ask = body.index('jet2_ask<0, 32, 64>(model->triangles);')
        self.assertLess(ask, body.index('TransformVertices(&this->transform, jet2_near.vertices);'))


@unittest.skipUnless(ACTMAN.is_file(), 'no Jet2 clone')
class MeshParts(unittest.TestCase):
    def test_a_mesh_asks_for_its_parts_before_it_reads_them(self):
        body = function_text(shadow_text('JSRF/Mission/ProgressMeshDraw.cpp'),
                             'void DrawMesh4(Progress * progress, ProgressMesh * mesh) {')
        self.assertLess(body.index('jet2_ask<0, 32>(mesh->parts);'), body.index('TransformVertex(&sphere.x, &sphere.x);'))
        loop = body.split('for (UINT i = 0; i < mesh->partCount; i++, part++) {\n', 1)[1].splitlines()
        self.assertIn('jet2_ask<64>(part);', loop[0])
        # the next part's sphere: only while there is a next part
        self.assertIn('if (i + 1 < mesh->partCount) jet2_ask<0>(part[1].partSphere);', loop[1])


class TheGameStopsItself(unittest.TestCase):
    """CActMan::Fatal leaves the game asleep for good behind a message about the disc: the log has to say so."""

    @unittest.skipUnless(ACTMAN.is_file(), 'needs the clone of Jet2')
    def test_the_log_says_so_first(self):
        body = function_text(shadow_text('JSRF/Event/ActMan.cpp'), 'void CActMan::Fatal() {')
        self.assertEqual(body.count('HostLog("THE GAME STOPPED ITSELF'), 1)
        self.assertLess(body.index('HostLog('), body.index('FadeOutMusic(0)'))


if __name__ == '__main__':
    unittest.main()
