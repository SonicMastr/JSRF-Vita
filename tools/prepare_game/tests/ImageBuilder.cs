// Makes small Xbox disc images (XDVDFS) byte by byte, with invented content. The layout: the volume descriptor in
// sector 32 of the game partition ("MICROSOFT*XBOX*MEDIA", root table's sector and size), and per folder a table of
// entries that form a binary tree: u16 left, u16 right (offsets in the table, in units of 4 bytes, 0 = none), u32
// first sector, u32 size, u8 attributes (0x10 = folder), u8 name length, the name, padded to 4 bytes. An entry does
// not cross a sector boundary; the unused bytes of a table are 0xFF.
using System;
using System.Collections.Generic;
using System.IO;
using System.Runtime.InteropServices;
using System.Text;
using Microsoft.Win32.SafeHandles;

namespace PrepareGame.Tests
{
    public sealed class Node
    {
        public string Name;
        public byte[] Content;
        public List<Node> Children;

        public static Node File(string name, byte[] content)
        {
            return new Node { Name = name, Content = content };
        }

        public static Node File(string name, int length)
        {
            return File(name, Pattern(name, length));
        }

        public static Node Folder(string name, params Node[] children)
        {
            return new Node { Name = name, Children = new List<Node>(children) };
        }

        // Invented bytes that differ from file to file.
        public static byte[] Pattern(string seed, int length)
        {
            byte[] bytes = new byte[length];
            uint state = 2166136261;
            foreach (char c in seed) state = unchecked((state ^ c) * 16777619);
            for (int i = 0; i < length; i++)
            {
                state = unchecked(state * 1103515245 + 12345);
                bytes[i] = (byte)(state >> 16);
            }
            return bytes;
        }
    }

    public sealed class BuiltImage
    {
        public byte[] Partition;
        // Where each file's or folder's directory entry lies in Partition, by path ("Media\a.bin").
        public Dictionary<string, int> Entries = new Dictionary<string, int>(StringComparer.OrdinalIgnoreCase);
        public int RootSector;

        public void Set16(int at, int value)
        {
            BitConverter.GetBytes((ushort)value).CopyTo(Partition, at);
        }

        public void Set32(int at, uint value)
        {
            BitConverter.GetBytes(value).CopyTo(Partition, at);
        }

        public uint Get32(int at)
        {
            return BitConverter.ToUInt32(Partition, at);
        }

        // Field offsets within an entry.
        public const int Left = 0, Right = 2, Sector = 4, Size = 8;

        // Writes the image with the game partition at the given byte offset. An offset makes a sparse file, so that
        // the gigabytes before a full disc's partition cost nothing.
        public string Write(string folder, long partitionOffset = 0, string name = "game.iso")
        {
            string path = Path.Combine(folder, name);
            using (FileStream stream = new FileStream(path, FileMode.Create, FileAccess.ReadWrite))
            {
                if (partitionOffset > 0) MakeSparse(stream.SafeFileHandle);
                stream.Position = partitionOffset;
                stream.Write(Partition, 0, Partition.Length);
            }
            return path;
        }

        [DllImport("kernel32.dll", SetLastError = true)]
        private static extern bool DeviceIoControl(SafeFileHandle handle, uint code, IntPtr input, int inputSize,
                                                   IntPtr output, int outputSize, out int returned, IntPtr overlapped);

        private static void MakeSparse(SafeFileHandle handle)
        {
            const uint FsctlSetSparse = 0x000900C4;
            int returned;
            DeviceIoControl(handle, FsctlSetSparse, IntPtr.Zero, 0, IntPtr.Zero, 0, out returned, IntPtr.Zero);
        }
    }

    public static class ImageBuilder
    {
        private const int SectorSize = 2048;

        private sealed class Builder
        {
            public readonly List<byte> Data = new List<byte>(new byte[33 * SectorSize]);
            public readonly Dictionary<string, int> Entries = new Dictionary<string, int>(StringComparer.OrdinalIgnoreCase);

            public int Allocate(byte[] content)
            {
                int sector = Data.Count / SectorSize;
                Data.AddRange(content);
                while (Data.Count % SectorSize != 0) Data.Add(0);
                return sector;
            }
        }

        private sealed class Entry
        {
            public Node Node;
            public string Path;
            public int Offset, Sector, Size;
        }

        public static BuiltImage Build(params Node[] root)
        {
            Builder builder = new Builder();
            int size;
            int sector = WriteFolder(builder, "", new List<Node>(root), out size);
            byte[] image = builder.Data.ToArray();
            byte[] magic = Encoding.ASCII.GetBytes("MICROSOFT*XBOX*MEDIA");
            magic.CopyTo(image, 32 * SectorSize);
            BitConverter.GetBytes(sector).CopyTo(image, 32 * SectorSize + 20);
            BitConverter.GetBytes(size).CopyTo(image, 32 * SectorSize + 24);
            magic.CopyTo(image, 32 * SectorSize + 0x7EC);
            BuiltImage built = new BuiltImage { Partition = image, RootSector = sector };
            foreach (KeyValuePair<string, int> pair in builder.Entries) built.Entries[pair.Key] = pair.Value;
            return built;
        }

        // Writes the children first, then the folder's table; returns the table's sector.
        private static int WriteFolder(Builder builder, string prefix, List<Node> children, out int size)
        {
            if (children.Count == 0)
            {
                size = 0;
                return 0;
            }
            children.Sort((a, b) => StringComparer.OrdinalIgnoreCase.Compare(a.Name, b.Name));
            List<Entry> entries = new List<Entry>();
            foreach (Node node in children)
            {
                Entry entry = new Entry { Node = node, Path = prefix + node.Name };
                if (node.Children != null)
                {
                    entry.Sector = WriteFolder(builder, entry.Path + "\\", node.Children, out entry.Size);
                }
                else
                {
                    entry.Size = node.Content.Length;
                    entry.Sector = node.Content.Length == 0 ? 0 : builder.Allocate(node.Content);
                }
                entries.Add(entry);
            }

            // Balanced tree in preorder: the root of the tree is the table's first entry.
            List<Entry> order = new List<Entry>();
            int[] left = new int[entries.Count], right = new int[entries.Count];
            Arrange(entries, 0, entries.Count, order, left, right);
            int offset = 0;
            foreach (Entry entry in order)
            {
                int length = (14 + entry.Node.Name.Length + 3) & ~3;
                if (offset / SectorSize != (offset + length - 1) / SectorSize)
                    offset = (offset / SectorSize + 1) * SectorSize;
                entry.Offset = offset;
                offset += length;
            }
            size = ((offset + SectorSize - 1) / SectorSize) * SectorSize;
            byte[] table = new byte[size];
            for (int i = 0; i < size; i++) table[i] = 0xFF;
            for (int i = 0; i < entries.Count; i++)
            {
                Entry entry = entries[i];
                int at = entry.Offset;
                BitConverter.GetBytes((ushort)(left[i] < 0 ? 0 : entries[left[i]].Offset / 4)).CopyTo(table, at);
                BitConverter.GetBytes((ushort)(right[i] < 0 ? 0 : entries[right[i]].Offset / 4)).CopyTo(table, at + 2);
                BitConverter.GetBytes(entry.Sector).CopyTo(table, at + 4);
                BitConverter.GetBytes(entry.Size).CopyTo(table, at + 8);
                table[at + 12] = (byte)(entry.Node.Children != null ? 0x10 : 0x20);
                table[at + 13] = (byte)entry.Node.Name.Length;
                for (int c = 0; c < entry.Node.Name.Length; c++) table[at + 14 + c] = (byte)entry.Node.Name[c];
            }
            int sector = builder.Allocate(table);
            foreach (Entry entry in entries) builder.Entries[entry.Path] = sector * SectorSize + entry.Offset;
            return sector;
        }

        // Returns the index of the root of entries[from, to), and appends the subtree in preorder to order.
        private static int Arrange(List<Entry> entries, int from, int to, List<Entry> order, int[] left, int[] right)
        {
            if (from >= to) return -1;
            int middle = (from + to) / 2;
            order.Add(entries[middle]);
            left[middle] = Arrange(entries, from, middle, order, left, right);
            right[middle] = Arrange(entries, middle + 1, to, order, left, right);
            return middle;
        }
    }
}
