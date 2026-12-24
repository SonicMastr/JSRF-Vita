// Reads a file past Windows' cache, so that checking a copy reads what is on the memory card and not what is still in
// memory. FILE_FLAG_NO_BUFFERING needs reads of whole sectors into a buffer that starts on a sector boundary, which a
// managed array does not promise; hence VirtualAlloc. Where the file system refuses, the file is read as usual.
using System;
using System.ComponentModel;
using System.IO;
using System.Runtime.InteropServices;
using Microsoft.Win32.SafeHandles;

namespace PrepareGame
{
    public sealed class UncachedFile : Stream
    {
        private const int BlockSize = 1 << 20;  // a multiple of every sector size

        private readonly SafeFileHandle file;
        private IntPtr block;
        private int have, used;
        private bool atEnd;

        private UncachedFile(SafeFileHandle file, IntPtr block)
        {
            this.file = file;
            this.block = block;
        }

        [DllImport("kernel32.dll", CharSet = CharSet.Unicode, SetLastError = true)]
        private static extern SafeFileHandle CreateFile(string name, uint access, uint share, IntPtr security,
                                                        uint disposition, uint flags, IntPtr template);

        [DllImport("kernel32.dll", SetLastError = true)]
        private static extern bool ReadFile(SafeFileHandle file, IntPtr buffer, int size, out int read, IntPtr overlapped);

        [DllImport("kernel32.dll", SetLastError = true)]
        private static extern IntPtr VirtualAlloc(IntPtr address, UIntPtr size, uint type, uint protect);

        [DllImport("kernel32.dll", SetLastError = true)]
        private static extern bool VirtualFree(IntPtr address, UIntPtr size, uint type);

        public static Stream Open(string path)
        {
            const uint GenericRead = 0x80000000, ShareRead = 1, OpenExisting = 3;
            const uint NoBuffering = 0x20000000, SequentialScan = 0x08000000;
            const uint CommitAndReserve = 0x3000, ReadWrite = 4;
            SafeFileHandle handle = CreateFile(path, GenericRead, ShareRead, IntPtr.Zero, OpenExisting,
                                               NoBuffering | SequentialScan, IntPtr.Zero);
            if (!handle.IsInvalid)
            {
                IntPtr block = VirtualAlloc(IntPtr.Zero, (UIntPtr)BlockSize, CommitAndReserve, ReadWrite);
                if (block != IntPtr.Zero)
                {
                    UncachedFile stream = new UncachedFile(handle, block);
                    if (stream.Fill()) return stream;
                    stream.Dispose();
                }
                else
                {
                    handle.Dispose();
                }
            }
            return new FileStream(path, FileMode.Open, FileAccess.Read, FileShare.Read, 1 << 16, FileOptions.SequentialScan);
        }

        // Reads the next block; false when the system refused.
        private bool Fill()
        {
            int read;
            if (!ReadFile(file, block, BlockSize, out read, IntPtr.Zero)) return false;
            have = read;
            used = 0;
            atEnd = read < BlockSize;  // the position is no longer on a sector boundary: nothing more may be read
            return true;
        }

        public override int Read(byte[] buffer, int offset, int count)
        {
            if (used == have)
            {
                if (atEnd) return 0;
                if (!Fill()) throw new IOException(new Win32Exception().Message);
            }
            int part = Math.Min(count, have - used);
            Marshal.Copy(IntPtr.Add(block, used), buffer, offset, part);
            used += part;
            return part;
        }

        protected override void Dispose(bool disposing)
        {
            const uint Release = 0x8000;
            if (block != IntPtr.Zero) VirtualFree(block, UIntPtr.Zero, Release);
            block = IntPtr.Zero;
            if (disposing) file.Dispose();
            base.Dispose(disposing);
        }

        public override bool CanRead { get { return true; } }
        public override bool CanSeek { get { return false; } }
        public override bool CanWrite { get { return false; } }
        public override long Length { get { throw new NotSupportedException(); } }

        public override long Position
        {
            get { throw new NotSupportedException(); }
            set { throw new NotSupportedException(); }
        }

        public override void Flush()
        {
        }

        public override long Seek(long offset, SeekOrigin origin)
        {
            throw new NotSupportedException();
        }

        public override void SetLength(long value)
        {
            throw new NotSupportedException();
        }

        public override void Write(byte[] buffer, int offset, int count)
        {
            throw new NotSupportedException();
        }
    }
}
