// Reads the files of an Xbox disc image (the XDVDFS file system), without changing the image.
//
// The volume descriptor is in sector 32 of the game partition: "MICROSOFT*XBOX*MEDIA", then the root folder table's
// first sector and size. A folder table holds entries that form a binary tree: u16 left, u16 right (offsets in the
// table in units of 4 bytes, 0 or 0xFFFF = none), u32 first sector, u32 size, u8 attributes (0x10 = folder), u8 name
// length, name. Sectors count from the start of the partition. Nothing read here is trusted: every offset and size is
// checked against the table's and the image's size, and a tree that visits an entry or a folder twice is damaged.
using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Text;
using System.Threading;

namespace PrepareGame
{
    public sealed class DiscImage : IGameSource
    {
        private const int SectorSize = 2048;
        private const int DescriptorSector = 32;
        private const int MaxTableSize = 4 << 20;
        private const string Magic = "MICROSOFT*XBOX*MEDIA";

        // Where the game partition starts: at 0 in an extracted image ("XISO"); the others are where it lies in a full
        // disc dump: of an original Xbox disc (0x18300000), and of the two later Xbox 360 disc layouts.
        private static readonly long[] PartitionOffsets = { 0, 0x18300000, 0x0FD90000, 0x02080000 };

        private readonly FileStream stream;
        private readonly long partition;
        private readonly List<SourceFile> files = new List<SourceFile>();
        private readonly List<string> folders = new List<string>();
        private readonly List<string> pastTheEnd = new List<string>();
        private readonly HashSet<uint> tables = new HashSet<uint>();
        private int entries;

        private DiscImage(FileStream stream, long partition)
        {
            this.stream = stream;
            this.partition = partition;
        }

        public IList<SourceFile> Files { get { return files; } }
        public IList<string> Folders { get { return folders; } }

        public static DiscImage Open(string path, CancellationToken cancel)
        {
            FileStream stream = new FileStream(path, FileMode.Open, FileAccess.Read, FileShare.Read, 1 << 16,
                                               FileOptions.SequentialScan);
            try
            {
                foreach (long offset in PartitionOffsets)
                {
                    byte[] descriptor = new byte[SectorSize];
                    if (!ReadAt(stream, offset + DescriptorSector * SectorSize, descriptor)) continue;
                    if (Encoding.ASCII.GetString(descriptor, 0, Magic.Length) != Magic) continue;
                    DiscImage image = new DiscImage(stream, offset);
                    image.ReadTree(BitConverter.ToUInt32(descriptor, 20), BitConverter.ToUInt32(descriptor, 24), cancel);
                    return image;
                }
                throw GameSources.Bad(WhyNot(stream));
            }
            catch
            {
                stream.Dispose();
                throw;
            }
        }

        // What a file without the Xbox volume descriptor probably is.
        private static string WhyNot(FileStream stream)
        {
            byte[] head = new byte[8];
            ReadAt(stream, 0, head);
            string text = Encoding.ASCII.GetString(head);
            if (text.StartsWith("CISO") || text.StartsWith("CCIM") || text.StartsWith("PK") || text.StartsWith("Rar!")
                || text.StartsWith("7z") || text.StartsWith("MComprHD"))
                return "This image is compressed. Unpack or convert it to a plain .iso file first.";
            byte[] volume = new byte[5];
            if (ReadAt(stream, 16 * SectorSize + 1, volume) && Encoding.ASCII.GetString(volume) == "CD001")
                return "This image holds only the video part of the disc, not the game. An ordinary PC DVD drive cannot "
                       + "read an Xbox game disc; make the image with a modded Xbox or a compatible drive.";
            return "This is not an Xbox disc image (it may be encrypted, compressed, cut off, or a different kind of file).";
        }

        private static bool ReadAt(FileStream stream, long position, byte[] buffer)
        {
            if (position + buffer.Length > stream.Length) return false;
            stream.Position = position;
            int done = 0;
            while (done < buffer.Length)
            {
                int read = stream.Read(buffer, done, buffer.Length - done);
                if (read == 0) return false;
                done += read;
            }
            return true;
        }

        private void ReadTree(uint rootSector, uint rootSize, CancellationToken cancel)
        {
            ReadFolder("", rootSector, rootSize, 0, cancel);
            if (pastTheEnd.Count > 0)
            {
                string some = string.Join(", ", pastTheEnd.Take(3));
                if (pastTheEnd.Count > 3) some += " and " + (pastTheEnd.Count - 3) + " more";
                throw Cut("Files reach past its end: " + some + ".");
            }
            // In the order they lie in the image, so that copying reads it from one end to the other.
            files.Sort((a, b) => a.Position.CompareTo(b.Position));
        }

        private static PrepareException Cut(string detail)
        {
            return GameSources.Bad("The image is cut off or damaged. " + detail + " Make the image again from your disc.");
        }

        private static PrepareException Damaged(string folder)
        {
            string where = folder.Length == 0 ? "the top folder" : folder.TrimEnd('\\');
            return GameSources.Bad("The image is damaged: the file list of " + where
                                   + " does not make sense. Make the image again from your disc.");
        }

        private void ReadFolder(string prefix, uint sector, uint size, int depth, CancellationToken cancel)
        {
            cancel.ThrowIfCancellationRequested();
            if (size == 0) return;
            if (depth > GameSources.MaxDepth || size > MaxTableSize || !tables.Add(sector)) throw Damaged(prefix);
            byte[] table = new byte[size];
            if (!ReadAt(stream, partition + (long)sector * SectorSize, table))
                throw Cut("The file list of " + (prefix.Length == 0 ? "the top folder" : prefix.TrimEnd('\\'))
                          + " lies past its end.");

            // A table of an empty folder may be all 0xFF.
            if (table.Length >= 4 && BitConverter.ToUInt32(table, 0) == 0xFFFFFFFF) return;

            HashSet<int> visited = new HashSet<int>();
            HashSet<string> names = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
            Stack<int> pending = new Stack<int>();
            pending.Push(0);
            while (pending.Count > 0)
            {
                int at = pending.Pop();
                if (at + 14 > table.Length || !visited.Add(at) || ++entries > GameSources.MaxEntries) throw Damaged(prefix);
                int left = BitConverter.ToUInt16(table, at);
                int right = BitConverter.ToUInt16(table, at + 2);
                uint first = BitConverter.ToUInt32(table, at + 4);
                uint length = BitConverter.ToUInt32(table, at + 8);
                bool isFolder = (table[at + 12] & 0x10) != 0;
                int nameLength = table[at + 13];
                // Both pointers 0xFFFF and a 0xFF length: an entry pointer that leads into the padding.
                if (nameLength == 0 || at + 14 + nameLength > table.Length
                    || (left == 0xFFFF && right == 0xFFFF && nameLength == 0xFF))
                    throw Damaged(prefix);
                string name = Encoding.GetEncoding(28591).GetString(table, at + 14, nameLength);  // Latin-1
                if (!FileNames.IsSafe(name))
                    throw GameSources.Bad("The image has a file name that cannot be used: \""
                                          + FileNames.Printable(prefix + name) + "\". It is damaged or not a game disc.");
                if (!names.Add(name)) throw Damaged(prefix);
                if (left != 0 && left != 0xFFFF) pending.Push(left * 4);
                if (right != 0 && right != 0xFFFF) pending.Push(right * 4);

                if (isFolder)
                {
                    folders.Add(prefix + name);
                    ReadFolder(prefix + name + "\\", first, length, depth + 1, cancel);
                }
                else
                {
                    long position = length == 0 ? 0 : partition + (long)first * SectorSize;
                    if (position + length > stream.Length) pastTheEnd.Add(prefix + name);
                    files.Add(new SourceFile(prefix + name, length, position));
                }
            }
        }

        // The files share the image's one stream, so only one of them is read at a time.
        public Stream OpenRead(SourceFile file)
        {
            return new Part(stream, file.Position, file.Size);
        }

        public void Dispose()
        {
            stream.Dispose();
        }

        private sealed class Part : Stream
        {
            private readonly FileStream image;
            private readonly long start, length;
            private long done;

            public Part(FileStream image, long start, long length)
            {
                this.image = image;
                this.start = start;
                this.length = length;
            }

            public override int Read(byte[] buffer, int offset, int count)
            {
                int wanted = (int)Math.Min(count, length - done);
                if (wanted <= 0) return 0;
                if (image.Position != start + done) image.Position = start + done;
                int read = image.Read(buffer, offset, wanted);
                if (read == 0) throw new EndOfStreamException("The image ends before the file does.");
                done += read;
                return read;
            }

            public override bool CanRead { get { return true; } }
            public override bool CanSeek { get { return false; } }
            public override bool CanWrite { get { return false; } }
            public override long Length { get { return length; } }

            public override long Position
            {
                get { return done; }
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
}
