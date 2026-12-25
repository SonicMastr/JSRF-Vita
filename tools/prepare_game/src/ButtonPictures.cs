// Puts the Vita's buttons (buttons\*.png, which are part of this program) into the copy of the game files. The game has
// its pictures of the Xbox pad's A, B, X and Y in one texture, a sheet that about twenty of its files hold. Files are
// changed on their way from the user's copy to the target, so a target that has the old pictures differs and is
// written again; the user's own copy is only read.
//
// The game program draws the same buttons over the sheet when it loads it (jet2/port/game/button_pictures.h), for files
// that came to the Vita another way. This is that file's work on a block of the texture, to the same bytes.
using System;
using System.Collections.Generic;
using System.Drawing;
using System.IO;

namespace PrepareGame
{
    public static class ButtonPictures
    {
        // The sheet's record: its key, four zeros, its width and height, its format (DXT3, one level) and its number of
        // smaller levels. The texels follow it.
        private const uint SheetKey = 0x3300DB46;
        private const uint SheetSize = 512;
        private const uint SheetFlags = 0x106;
        private const int RecordBytes = 32, BlockBytes = 16;
        private static readonly uint[] Record = { SheetKey, 0, 0, 0, 0, SheetSize, SheetFlags, 0 };

        // The folders of Media whose files hold the sheet.
        private static readonly string[] Folders = { "Media\\Disp\\", "Media\\Garage\\", "Media\\Mark\\" };

        public sealed class Picture
        {
            private readonly Color[] texels;

            public Picture(string name, int x, int y)
            {
                Name = name;
                X = x;
                Y = y;
                using (Stream file = typeof(ButtonPictures).Assembly.GetManifestResourceStream(name))
                using (Bitmap bitmap = new Bitmap(file))
                {
                    Width = bitmap.Width;
                    Height = bitmap.Height;
                    texels = new Color[Width * Height];
                    for (int i = 0; i < texels.Length; i++) texels[i] = bitmap.GetPixel(i % Width, i / Width);
                }
            }

            public string Name { get; private set; }
            public int X { get; private set; }  // its place in the sheet
            public int Y { get; private set; }
            public int Width { get; private set; }
            public int Height { get; private set; }

            public Color At(int x, int y)
            {
                return texels[y * Width + x];
            }
        }

        // The two that stand beside YES and NO, and the small row.
        public static readonly IList<Picture> All = new[] { new Picture("pair.png", 2, 460), new Picture("row.png", 1, 312) };

        // The file's bytes as the target is to have them.
        public static Stream Through(string gamePath, Stream file)
        {
            if (!MayHoldTheSheet(gamePath)) return file;
            using (file)
            {
                MemoryStream whole = new MemoryStream();
                file.CopyTo(whole);
                byte[] bytes = whole.ToArray();
                Draw(bytes);
                return new MemoryStream(bytes, false);
            }
        }

        private static bool MayHoldTheSheet(string gamePath)
        {
            foreach (string folder in Folders)
                if (gamePath.StartsWith(folder, StringComparison.OrdinalIgnoreCase)
                    && gamePath.EndsWith(".dat", StringComparison.OrdinalIgnoreCase))
                    return true;
            return false;
        }

        private static void Draw(byte[] file)
        {
            const int SheetBytes = (int)(SheetSize * SheetSize);
            for (int at = 0; at + RecordBytes + SheetBytes <= file.Length; at += 4)
            {
                if (!IsRecord(file, at)) continue;
                foreach (Picture picture in All) Draw(picture, file, at + RecordBytes);
                at += RecordBytes + SheetBytes - 4;
            }
        }

        private static bool IsRecord(byte[] file, int at)
        {
            for (int i = 0; i < Record.Length; i++)
                if (BitConverter.ToUInt32(file, at + i * 4) != Record[i]) return false;
            return true;
        }

        // A block of the texture is 4 x 4 texels in 16 bytes, 8 of alpha, which stay, and 8 of colour.
        private static void Draw(Picture picture, byte[] file, int sheet)
        {
            for (int blockY = picture.Y & ~3; blockY < picture.Y + picture.Height; blockY += 4)
                for (int blockX = picture.X & ~3; blockX < picture.X + picture.Width; blockX += 4)
                {
                    int colours = sheet + (blockY / 4 * (int)(SheetSize / 4) + blockX / 4) * BlockBytes + 8;
                    Color[] block = ReadBlock(file, colours);
                    for (int i = 0; i < 16; i++)
                    {
                        int x = blockX + i % 4 - picture.X, y = blockY + i / 4 - picture.Y;
                        if (x >= 0 && x < picture.Width && y >= 0 && y < picture.Height) block[i] = picture.At(x, y);
                    }
                    WriteBlock(file, colours, block);
                }
        }

        // The colours of a block: two in 5:6:5 bits, then two bits a texel that take the first, the second, or one a
        // third or two thirds of the way between them.
        private static Color[] ReadBlock(byte[] file, int at)
        {
            Color[] palette = Palette(BitConverter.ToUInt16(file, at), BitConverter.ToUInt16(file, at + 2));
            Color[] texels = new Color[16];
            for (int i = 0; i < 16; i++) texels[i] = palette[file[at + 4 + i / 4] >> (i % 4 * 2) & 3];
            return texels;
        }

        // The block's two colours are the two of its texels that are furthest apart.
        private static void WriteBlock(byte[] file, int at, Color[] texels)
        {
            int first = 0, second = 0, most = -1;
            for (int i = 0; i < 16; i++)
                for (int j = i; j < 16; j++)
                    if (Apart(texels[i], texels[j]) > most)
                    {
                        most = Apart(texels[i], texels[j]);
                        first = i;
                        second = j;
                    }
            int one = To565(texels[first]), other = To565(texels[second]);
            int larger = Math.Max(one, other), smaller = Math.Min(one, other);
            BitConverter.GetBytes((ushort)larger).CopyTo(file, at);
            BitConverter.GetBytes((ushort)smaller).CopyTo(file, at + 2);
            Color[] palette = Palette(larger, smaller);
            for (int row = 0; row < 4; row++)
            {
                int bits = 0;
                for (int column = 0; column < 4; column++) bits |= Nearest(palette, texels[row * 4 + column]) << (column * 2);
                file[at + 4 + row] = (byte)bits;
            }
        }

        private static int Nearest(Color[] palette, Color texel)
        {
            int nearest = 0;
            for (int i = 1; i < 4; i++)
                if (Apart(texel, palette[i]) < Apart(texel, palette[nearest])) nearest = i;
            return nearest;
        }

        private static Color[] Palette(int first, int second)
        {
            Color a = From565(first), b = From565(second);
            return new[] { a, b, Third(a, b), Third(b, a) };
        }

        // A third of the way from one colour to another.
        private static Color Third(Color from, Color to)
        {
            return Color.FromArgb((2 * from.R + to.R) / 3, (2 * from.G + to.G) / 3, (2 * from.B + to.B) / 3);
        }

        private static Color From565(int bits)
        {
            return Color.FromArgb((bits >> 11) * 255 / 31, (bits >> 5 & 63) * 255 / 63, (bits & 31) * 255 / 31);
        }

        private static int To565(Color colour)
        {
            return (colour.R * 31 + 127) / 255 << 11 | (colour.G * 63 + 127) / 255 << 5 | (colour.B * 31 + 127) / 255;
        }

        private static int Apart(Color a, Color b)
        {
            int r = a.R - b.R, g = a.G - b.G, blue = a.B - b.B;
            return r * r + g * g + blue * blue;
        }
    }
}
