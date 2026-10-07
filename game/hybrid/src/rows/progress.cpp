// game::replacements()'s rows for one area (spec M12-D9):
// the game-progress object at 0x001EFFB0 (game/src/progress/, spec M12 §3) and the folded getter among its methods
// (game/src/common/read_dword_at_0c.cpp).
#include "rows/rows.h"

#include "common/read_dword_at_0c.h"
#include "footprints.h"
#include "footprints_text.h"
#include "progress/progress.h"

namespace game::rows {
namespace {

using progress::Progress;

// Every footprint of a list, in order: for a method that writes its object and an argument's memory.
template <FootprintFunction... Functions>
void all_of(const FootprintCall& call, Footprint& out) {
    (Functions(call, out), ...);
}

// The object (spec M12-D6): it lies in the game globals, which A/B compares anyway, but the row still names it.
constexpr FootprintFunction kObject = footprints::object_at_ecx<sizeof(Progress)>;
// 0x0003A4C0's two output dwords, stack arguments 0 and 1.
constexpr FootprintFunction kTwoOptions =
    all_of<footprints::object_at_argument<0, 4>, footprints::object_at_argument<1, 4>>;
// 0x0003AB60: the object (it saves the spot-map rows into its block) and the whole save file it writes.
constexpr FootprintFunction kSaveFile =
    all_of<footprints::object_at_ecx<sizeof(Progress)>, footprints::object_at_argument<0, progress::kSaveFileBytes>>;

}  // namespace

std::vector<Replacement> progress() {
    return {
        // The progress object's methods (game/src/progress/), all called with ECX = 0x001EFFB0. A __thiscall method
        // with stack arguments binds with JSRF_REPLACE_THISCALL (spec M12-D4), one without with JSRF_REPLACE_FASTCALL.
        // A method that only reads names no footprint memory; one that writes names its object (spec M12-D6).
        //
        // Event flags and status bits (flags.cpp).
        with_footprint(JSRF_REPLACE_THISCALL(0x00039B50, progress::flag_matches, "8B442404568B"), footprints::nothing),
        with_footprint(JSRF_REPLACE_THISCALL(0x00039BE0, progress::write_flag, "8B5424048BC256"), kObject),
        // flags_all_match and write_flags differ at their 6th byte (PUSH EBP or PUSH ESI).
        with_footprint(JSRF_REPLACE_THISCALL(0x00039D40, progress::flags_all_match, "538B5C240C55"),
                       footprints::nothing),
        with_footprint(JSRF_REPLACE_THISCALL(0x00039D80, progress::write_flags, "538B5C240C5633"), kObject),
        with_footprint(JSRF_REPLACE_THISCALL(0x00039DB0, progress::flag_is_set, "8B4424088B54240425"),
                       footprints::nothing),
        // The light's constructor (0x0003E5F0, rows/text.cpp) has set_flag's first 7 bytes: they differ at the 8th.
        with_footprint(JSRF_REPLACE_THISCALL(0x00039DE0, progress::set_flag, "8B44240C8B542408"), kObject),
        with_footprint(JSRF_REPLACE_THISCALL(0x0003AE20, progress::clear_flag_set, "8B44240483F803"), kObject),
        // clear_status_bit and status_bit differ at their 11th byte (the JAE's distance).
        with_footprint(JSRF_REPLACE_THISCALL(0x00039CF0, progress::clear_status_bit, "8BC18B4C240483F9207311"),
                       kObject),
        with_footprint(JSRF_REPLACE_THISCALL(0x00039D10, progress::status_bit, "8BC18B4C240483F9207314"),
                       footprints::nothing),
        // Spots (spots.cpp). The bit-set methods share long prefixes and differ in their field's offset.
        with_footprint(JSRF_REPLACE_THISCALL(0x00039E10, progress::open_spot,
                                             "8BC18B4C240481F90001000073188BD1C1EA058D8490D8"),
                       kObject),
        with_footprint(JSRF_REPLACE_THISCALL(0x00039E40, progress::spot_is_open,
                                             "8B4424043D000100008BD17322568BC883E11FBE01000000D3E6C1E80585B482D8"),
                       footprints::nothing),
        with_footprint(JSRF_REPLACE_THISCALL(0x00039E80, progress::mark_spot_done, "8B4424043D000100008BD1731F"),
                       kObject),
        with_footprint(JSRF_REPLACE_THISCALL(0x00039EB0, progress::spot_done_recently,
                                             "8B4424043D000100008BD17322568BC883E11FBE01000000D3E6C1E80585B48218"),
                       footprints::nothing),
        with_footprint(JSRF_REPLACE_THISCALL(0x00039EF0, progress::spot_open_not_done, "568B74240881"),
                       footprints::nothing),
        with_footprint(JSRF_REPLACE_FASTCALL(0x00039F40, progress::clear_recent_spots, "578DB9180100"), kObject),
        with_footprint(JSRF_REPLACE_FASTCALL(0x00039F60, progress::copy_done_to_recent_spots, "8B81F8000000"),
                       kObject),
        with_footprint(JSRF_REPLACE_FASTCALL(0x00039FD0, progress::count_recent_spots, "515355565733C08D9918"),
                       footprints::nothing),
        // count_stage_spots does not read ECX (MOV ECX,[ESP+4] first) and pops its argument: stdcall.
        JSRF_REPLACE_STDCALL(0x0003A0A0, progress::count_stage_spots, "8B4C240433D2"),
        with_footprint(JSRF_REPLACE_THISCALL(0x0003A130, progress::count_recent_stage_spots, "515355568B74"),
                       footprints::nothing),
        with_footprint(JSRF_REPLACE_THISCALL(0x0003A2B0, progress::spot_is_done, "8B4424046BC0"), footprints::nothing),
        // Single values (values.cpp). The 4-byte methods are patched through their alignment padding (spec M12-D5).
        with_footprint(JSRF_REPLACE_FASTCALL(0x00039C70, progress::increment_counter, "FF4104C39090"), kObject),
        with_footprint(JSRF_REPLACE_THISCALL(0x00039C80, progress::set_value_08, "8B442404894108"), kObject),
        with_footprint(JSRF_REPLACE_THISCALL(0x00039C90, progress::set_value_0c, "8B44240489410C"), kObject),
        with_footprint(JSRF_REPLACE_FASTCALL(0x0003A900, progress::count_frame, "FF4110C39090"), kObject),
        with_footprint(JSRF_REPLACE_THISCALL(0x0003AE00, progress::get_counter_and_seconds, "568B74240885F674"),
                       footprints::object_at_argument<0, 8>),
        // save_file_size does not read ECX and takes no argument: cdecl. Its bytes are its whole body.
        JSRF_REPLACE(0x0003A910, progress::save_file_size, "B860350000C3"),
        // Stage values. stage_slot and set_stage_slot differ only at their 83rd byte (a load or a store).
        with_footprint(JSRF_REPLACE_THISCALL(0x0003A2F0, progress::set_stage_bit, "568B74240833"), kObject),
        with_footprint(JSRF_REPLACE_THISCALL(0x0003A340, progress::stage_slot,
                                             "578B7C240C83FFFF744F83FF50734A53568B74241033D28BC6C1E810BB0A000000F7F38B"
                                             "C625FFFF0000BE0A0000008D1C9233D2F7F65E8D045A8B048588FC1E008D14808B442414"
                                             "C1E20403D78D54505E8B04"),
                       footprints::nothing),
        with_footprint(JSRF_REPLACE_THISCALL(0x0003A3A0, progress::set_stage_slot,
                                             "578B7C240C83FFFF744F83FF50734A53568B74241033D28BC6C1E810BB0A000000F7F38B"
                                             "C625FFFF0000BE0A0000008D1C9233D2F7F65E8D045A8B048588FC1E008D14808B442414"
                                             "C1E20403D78D54505E8B44"),
                       kObject),
        with_footprint(JSRF_REPLACE_THISCALL(0x0003A400, progress::fill_stage_slot, "538B5C240C83"), kObject),
        // Options.
        with_footprint(JSRF_REPLACE_THISCALL(0x0003A4A0, progress::set_options_ab, "8B4424048B54"), kObject),
        with_footprint(JSRF_REPLACE_THISCALL(0x0003A4C0, progress::get_options_ab, "8B8178290000"), kTwoOptions),
        with_footprint(JSRF_REPLACE_THISCALL(0x0003A4E0, progress::set_option_c, "8B442404898180"), kObject),
        with_footprint(JSRF_REPLACE_FASTCALL(0x0003A4F0, progress::option_c, "8B8180290000"), footprints::nothing),
        with_footprint(JSRF_REPLACE_THISCALL(0x0003A500, progress::set_value_29f8, "8B4424048981F8"), kObject),
        with_footprint(JSRF_REPLACE_FASTCALL(0x0003A510, progress::value_29f8, "8B81F8290000"), footprints::nothing),
        // Bit sets.
        with_footprint(JSRF_REPLACE_THISCALL(0x0003A520, progress::set_bit_29fc,
                                             "8BC18B4C240481F90001000073188BD1C1EA058D8490FC"),
                       kObject),
        with_footprint(JSRF_REPLACE_THISCALL(0x0003A550, progress::set_bit_2a1c, "8BC18B4C240481F90004"), kObject),
        with_footprint(JSRF_REPLACE_THISCALL(0x0003A580, progress::bit_2a1c, "8B4424043D0004"), footprints::nothing),
        with_footprint(JSRF_REPLACE_FASTCALL(0x0003A5C0, progress::count_bits_2a1c, "515355565733C08D991C"),
                       footprints::nothing),
        with_footprint(JSRF_REPLACE_THISCALL(0x0003A890, progress::set_bit_34cc, "8BC18B4C240481F90002"), kObject),
        with_footprint(JSRF_REPLACE_THISCALL(0x0003A8C0, progress::bit_34cc, "8B4424043D0002"), footprints::nothing),
        // Tallies: the three switch methods differ at their 9th byte (the JE's distance).
        with_footprint(JSRF_REPLACE_THISCALL(0x0003A750, progress::increment_tally, "8B44240483E8007418"), kObject),
        with_footprint(JSRF_REPLACE_THISCALL(0x0003A780, progress::tally, "8B44240483E800741D"), footprints::nothing),
        with_footprint(JSRF_REPLACE_THISCALL(0x0003A7B0, progress::set_tally, "8B44240483E8007420"), kObject),
        with_footprint(JSRF_REPLACE_THISCALL(0x0003AEA0, progress::clear_tally, "8B44240433D2"), kObject),
        // Spot maps: the four differ in their table's offset and in a load or a store.
        with_footprint(JSRF_REPLACE_THISCALL(0x0003A7F0, progress::set_spot_map,
                                             "8B5424048B4424108D04828B5424088D148203C28B54240C89948158"),
                       kObject),
        with_footprint(JSRF_REPLACE_THISCALL(0x0003A820, progress::spot_map,
                                             "8B5424048B44240C8D04828B5424088D148203C28B848158"),
                       footprints::nothing),
        with_footprint(JSRF_REPLACE_THISCALL(0x0003A840, progress::set_spot_map_value,
                                             "8B5424048B4424108D04828B5424088D148203C28B54240C899481F8"),
                       kObject),
        with_footprint(JSRF_REPLACE_THISCALL(0x0003A870, progress::spot_map_value,
                                             "8B5424048B44240C8D04828B5424088D148203C28B8481F8"),
                       footprints::nothing),
        // Records (records.cpp). get_record writes only the caller's ten dwords.
        with_footprint(JSRF_REPLACE_THISCALL(0x0003A690, progress::get_record, "5355568BF18B"),
                       footprints::object_at_argument<3, sizeof(progress::RecordView)>),
        with_footprint(JSRF_REPLACE_THISCALL(0x0003B7E0, progress::submit_record, "51538BD98B4C"), kObject),
        // insert_default_records (0x00077400, outside the progress file) is cdecl; it writes only the object at
        // 0x001EFFB0, inside the globals.
        JSRF_REPLACE(0x00077400, progress::insert_default_records, "83EC40535556"),
        // Save files (save.cpp). load_save also writes the scratch at 0x00231D40, inside the globals.
        with_footprint(JSRF_REPLACE_THISCALL(0x0003A920, progress::load_save, "558D6C248C81"), kObject),
        with_footprint(JSRF_REPLACE_THISCALL(0x0003AB60, progress::write_save, "83EC5453558B"), kSaveFile),
        // Resets and backups (lifecycle.cpp). The three keeping resets differ only at their 24th byte (the CALL's
        // displacement to 0x0003AED0, which moves with the call site).
        with_footprint(JSRF_REPLACE_FASTCALL(0x0003AED0, progress::reset, "83EC08535556"), kObject),
        with_footprint(JSRF_REPLACE_FASTCALL(0x0003B3C0, progress::reset_spot_maps, "5356578D81F8"), kObject),
        with_footprint(JSRF_REPLACE_FASTCALL(0x0003B420, progress::reset_keeping_flag_set_3,
                                             "53568BD957B9420D00008D7304BF401D2300F3A58BCBE895"),
                       kObject),
        with_footprint(JSRF_REPLACE_FASTCALL(0x0003B5A0, progress::reset_keeping_records,
                                             "53568BD957B9420D00008D7304BF401D2300F3A58BCBE815"),
                       kObject),
        with_footprint(JSRF_REPLACE_FASTCALL(0x0003B640, progress::reset_keeping_options,
                                             "53568BD957B9420D00008D7304BF401D2300F3A58BCBE875"),
                       kObject),
        with_footprint(JSRF_REPLACE_FASTCALL(0x0003B680, progress::back_up, "568BC157B942"), kObject),
        with_footprint(JSRF_REPLACE_FASTCALL(0x0003B6A0, progress::restore_keeping_flag_set_3, "8BD156578D42"),
                       kObject),
        with_footprint(JSRF_REPLACE_FASTCALL(0x0003B6F0, progress::restore_keeping_records, "538BD956578D"),
                       kObject),
        with_footprint(JSRF_REPLACE_FASTCALL(0x0003B790, progress::restore, "568BC1578D50"), kObject),
        // The scalar deleting destructor (0x0003B7C0, a function Ghidra did not define: the vtable 0x001CA3D8's slot)
        // frees through _free when bit 0 of its argument is set.
        lockstep_only(with_footprint(JSRF_REPLACE_THISCALL(0x0003B7C0, progress::destroy, "F644240401568BF1C706D8"),
                                     footprints::object_at_ecx<4>),
                      kKernelCalls),
        // The folded getter 0x00039CA0 (MOV EAX,[ECX+0xC]; RET, spec M12-D8), patched through its padding.
        with_footprint(JSRF_REPLACE_FASTCALL(0x00039CA0, common::read_dword_at_0c, "8B410CC39090"),
                       footprints::nothing),
        // The status bit that mirrors itself in the task manager's game values (status.cpp). Its first 10 bytes are
        // clear_status_bit's and status_bit's; they differ at the JAE's distance.
        with_footprint(JSRF_REPLACE_THISCALL(0x00039CB0, progress::set_status_bit, "8BC18B4C240483F9207325"),
                       footprints::status_bit_set),
    };
}

}  // namespace game::rows
