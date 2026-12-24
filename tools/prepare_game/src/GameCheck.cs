// Checks that a source holds Jet Set Radio Future before anything is copied, by the header of its default.xbe.
//
// The field offsets are the XBE header's, as the XBE parser the clean-up removed read them (git tag
// before-jet2-cleanup, host_common/xbe/xbe.cpp).
// Header: 0x000 "XBEH", 0x104 base address (0x10000), 0x108 size of the headers, 0x118 certificate address, 0x11C
// number of sections, 0x120 section headers' address (0x38 bytes each: the data's offset in the file at 0x0C, its
// size at 0x10). Certificate: 0x08 title number, 0x0C title name (40 UTF-16 characters), 0xA0 region bits (1 North
// America). Addresses are memory addresses; the header lies at the base address, so their place in the file is
// address minus base.
using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Text;

namespace PrepareGame
{
    public sealed class GameInfo
    {
        public string Title { get; set; }
        public int FileCount { get; set; }
        public long TotalBytes { get; set; }
        public IList<string> Warnings { get; set; }
    }

    public static class GameCheck
    {
        public const uint TitleNumber = 0x5345000A;
        private const uint BaseAddress = 0x10000;
        private const int MaxHeaders = 1 << 20;
        private const uint NorthAmerica = 1;

        public static GameInfo Inspect(IGameSource source)
        {
            SourceFile xbe = source.Files.FirstOrDefault(f => Same(f.Path, "default.xbe"));
            if (xbe == null)
                throw new PrepareException(Outcome.WrongGame, "There is no default.xbe at the top of this disc or folder, "
                                           + "so it is not Jet Set Radio Future.");

            SourceFile half = source.Files.FirstOrDefault(
                f => f.Path.EndsWith(Copier.PartSuffix, StringComparison.OrdinalIgnoreCase));
            if (half != null)
                throw GameSources.Bad("This is a copy that was broken off: it holds the half file " + half.Path
                                      + ". Choose your disc image or a complete folder.");

            GameInfo info = ReadCertificate(source, xbe);
            if (!source.Folders.Any(f => Same(f, "Media")))
                throw GameSources.Bad("There is no Media folder next to default.xbe. The copy of the game is not complete.");
            info.FileCount = source.Files.Count;
            info.TotalBytes = source.Files.Sum(f => f.Size);
            return info;
        }

        private static bool Same(string a, string b)
        {
            return string.Equals(a, b, StringComparison.OrdinalIgnoreCase);
        }

        private static PrepareException NotAnExecutable()
        {
            return GameSources.Bad("default.xbe is not an Xbox program. The copy of the game is damaged or encrypted.");
        }

        private static GameInfo ReadCertificate(IGameSource source, SourceFile xbe)
        {
            byte[] headers = ReadStart(source, xbe);
            if (headers.Length < 0x178 || Encoding.ASCII.GetString(headers, 0, 4) != "XBEH") throw NotAnExecutable();
            uint baseAddress = BitConverter.ToUInt32(headers, 0x104);
            uint headerSize = BitConverter.ToUInt32(headers, 0x108);
            if (baseAddress != BaseAddress || headerSize < 0x178 || headerSize > headers.Length) throw NotAnExecutable();
            long certificate = Offset(headers, 0x118, 0xB0, headerSize);
            CheckSectionsAreThere(headers, headerSize, xbe.Size);

            int at = (int)certificate;
            uint title = BitConverter.ToUInt32(headers, at + 0x08);
            string name = Encoding.Unicode.GetString(headers, at + 0x0C, 80).Split('\0')[0].Trim();
            uint region = BitConverter.ToUInt32(headers, at + 0xA0);
            if (title != TitleNumber)
                throw new PrepareException(Outcome.WrongGame, "This is not Jet Set Radio Future: it is \""
                                           + FileNames.Printable(name) + "\" (title number 0x" + title.ToString("X8") + ").");

            GameInfo info = new GameInfo { Title = name, Warnings = new List<string>() };
            if ((region & NorthAmerica) == 0)
                info.Warnings.Add("This is not the North American (NTSC-U) release of the game. The port is made for "
                                  + "NTSC-U, so this copy may not work.");
            return info;
        }

        // The start of the file, as far as headers can reach.
        private static byte[] ReadStart(IGameSource source, SourceFile xbe)
        {
            byte[] bytes = new byte[Math.Min(xbe.Size, MaxHeaders)];
            using (Stream stream = source.OpenRead(xbe))
            {
                int done = 0;
                while (done < bytes.Length)
                {
                    int read = stream.Read(bytes, done, bytes.Length - done);
                    if (read == 0) throw GameSources.Bad("default.xbe is cut off.");
                    done += read;
                }
            }
            return bytes;
        }

        // The file offset of the address stored at field, when `length` bytes from it lie within the headers.
        private static long Offset(byte[] headers, int field, long length, uint headerSize)
        {
            long offset = (long)BitConverter.ToUInt32(headers, field) - BaseAddress;
            if (offset < 0 || offset + length > headerSize) throw NotAnExecutable();
            return offset;
        }

        // An executable that was cut off still has its headers, so the sections' data is checked to be there.
        private static void CheckSectionsAreThere(byte[] headers, uint headerSize, long fileSize)
        {
            const int SectionHeader = 0x38;
            uint count = BitConverter.ToUInt32(headers, 0x11C);
            if (count > headerSize / SectionHeader) throw NotAnExecutable();
            long first = Offset(headers, 0x120, (long)count * SectionHeader, headerSize);
            for (int i = 0; i < count; i++)
            {
                int at = (int)first + i * SectionHeader;
                long end = (long)BitConverter.ToUInt32(headers, at + 0x0C) + BitConverter.ToUInt32(headers, at + 0x10);
                if (end > fileSize) throw GameSources.Bad("default.xbe is cut off. Copy the game again from your disc.");
            }
        }
    }
}
