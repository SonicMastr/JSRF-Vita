// Knobs of the PC implementation of the OS interface, for the tests.
#pragma once

#include <stddef.h>

namespace jet2::os {

// Lets block_alloc give out only this much more than it has out now; 0: back to the Vita's usual user budget (300 MB).
void set_memory_headroom(size_t bytes);

// While held, a block_alloc or block_alloc_unset waits, as a slow system call would, and is counted.
void hold_block_allocs(bool hold);
int held_block_allocs();

// The mutexes made and not destroyed.
int live_mutexes();

// Every file read and write first sleeps this long (overlapped I/O tests).
void set_io_delay(unsigned us);

// The questions about a path (path_info, list_directory) since the last call of this.
int count_path_questions();

// What a suspend does on the Vita: every file open now fails each call from here on, but for file_close (file_gone).
void lose_open_files();

}  // namespace jet2::os
