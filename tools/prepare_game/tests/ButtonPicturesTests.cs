// The Vita's buttons in the copy of the game's sheet of pictures, on sheets with invented content.
using System;
using System.Drawing;
using System.IO;
using System.Linq;
using System.Threading;

namespace PrepareGame.Tests
{
    public static class ButtonPicturesTests
    {
        private const int Before = 0x70, SheetBytes = 512 * 512, After = 48;
        private const string Sheet = "data\\jsrf\\game\\Media\\Disp\\SprNorm.dat";

        // A file with something before the sheet's record, the sheet, and something after it.
        private static byte[] FileWithSheet(uint key = 0x3300DB46, uint size = 512, uint flags = 0x106)
        {
            byte[] file = Node.Pattern("sheet", Before + 32 + SheetBytes + After);
            uint[] record = { key, 0, 0, 0, 0, size, flags, 0 };
            Buffer.BlockCopy(record, 0, file, Before, 32);
            return file;
        }

        private static string Image(byte[] sprites, string folder = "Disp")
        {
            return ImageBuilder.Build(new[]
            {
                Node.File("default.xbe", GameCheckTests.Xbe()),
                Node.Folder("Media", Node.Folder(folder, Node.File("SprNorm.dat", sprites))),
            }).Write(TestMain.NewFolder());
        }

        private static JobResult Run(string from, string to, bool check = false)
        {
            return new Job { From = from, To = to, CheckOnly = check, ChunkSize = 4096 }.Run(CancellationToken.None, null);
        }

        private static byte[] Prepared(string image, string target)
        {
            JobResult result = Run(image, target);
            Check.Equal(Outcome.Ready, result.Outcome, "outcome of <" + result.Message + ">");
            return File.ReadAllBytes(Path.Combine(target, Sheet));
        }

        // The colour of a texel, read here from the DXT3 block and not with the program's own code.
        private static Color Texel(byte[] file, int x, int y)
        {
            int at = Before + 32 + (y / 4 * 128 + x / 4) * 16 + 8;
            int[] ends = { BitConverter.ToUInt16(file, at), BitConverter.ToUInt16(file, at + 2) };
            int which = file[at + 4 + y % 4] >> (x % 4 * 2) & 3;
            int[] weight = { 3, 0, 2, 1 };  // thirds of the first colour
            Func<int, int, int> part = (shift, top) =>
                ((ends[0] >> shift & top) * weight[which] + (ends[1] >> shift & top) * (3 - weight[which])) * 255 / (3 * top);
            return Color.FromArgb(part(11, 31), part(5, 63), part(0, 31));
        }

        private static int Distance(Color a, Color b)
        {
            return Math.Abs(a.R - b.R) + Math.Abs(a.G - b.G) + Math.Abs(a.B - b.B);
        }

        [Test]
        public static void TheCopyShowsThePicturesOfTheRepository()
        {
            byte[] sheet = Prepared(Image(FileWithSheet()), TestMain.NewFolder());
            foreach (ButtonPictures.Picture picture in ButtonPictures.All)
            {
                long apart = 0;
                for (int y = 0; y < picture.Height; y++)
                    for (int x = 0; x < picture.Width; x++)
                        apart += Distance(Texel(sheet, picture.X + x, picture.Y + y), picture.At(x, y));
                Check.True(apart / (picture.Width * picture.Height) < 24,
                           picture.Name + " is as it should be, not " + apart / (picture.Width * picture.Height) + " off");
            }
        }

        [Test]
        public static void TheRestOfTheFileAndEveryAlphaStay()
        {
            byte[] before = FileWithSheet(), after = Prepared(Image(before), TestMain.NewFolder());
            Check.Equal(before.Length, after.Length, "length");
            int changed = 0;
            for (int i = 0; i < before.Length; i++)
            {
                if (before[i] == after[i]) continue;
                changed++;
                int at = i - Before - 32;
                Check.True(at >= 0 && at < SheetBytes && at % 16 >= 8, "only colours of the sheet change, not byte " + i);
                int x = at / 16 % 128 * 4, y = at / 16 / 128 * 4;
                Check.True(ButtonPictures.All.Any(p => x + 4 > p.X && x < p.X + p.Width && y + 4 > p.Y && y < p.Y + p.Height),
                           "a block of a picture, not the one at " + x + ", " + y);
            }
            Check.True(changed > 1000, "the pictures are new: " + changed + " bytes");
        }

        [Test]
        public static void ACopyWithTheOldPicturesIsBroughtUpToDate()
        {
            string image = Image(FileWithSheet()), target = TestMain.NewFolder();
            byte[] prepared = Prepared(image, target);
            Check.Equal(0, Run(image, target).Written, "written again");
            Check.Equal(Outcome.Ready, Run(image, target, true).Outcome, "the check knows the new pictures");

            File.WriteAllBytes(Path.Combine(target, Sheet), FileWithSheet());
            Check.Equal(Outcome.NotComplete, Run(image, target, true).Outcome, "the check sees the old pictures");
            JobResult result = Run(image, target);
            Check.Equal(1, result.Written, "written");
            Check.Equal(1, result.Skipped, "skipped");
            Check.Bytes(prepared, File.ReadAllBytes(Path.Combine(target, Sheet)), "the sheet");
        }

        [Test]
        public static void TheUsersOwnCopyIsNotChanged()
        {
            string folder = TestMain.NewFolder();
            SourceTests.WriteFolder(folder, new[]
            {
                Node.File("default.xbe", GameCheckTests.Xbe()),
                Node.Folder("Media", Node.Folder("Disp", Node.File("SprNorm.dat", FileWithSheet()))),
            });
            Prepared(folder, TestMain.NewFolder());
            Check.Bytes(FileWithSheet(), File.ReadAllBytes(Path.Combine(folder, "Media\\Disp\\SprNorm.dat")), "the source");
        }

        [Test]
        public static void OtherPicturesStay()
        {
            foreach (byte[] other in new[]
            {
                FileWithSheet(key: 0x3300DB47), FileWithSheet(size: 256), FileWithSheet(flags: 0x105),
                FileWithSheet().Take(Before + 32 + SheetBytes - 1).ToArray(),  // a sheet that is cut off
                FileWithSheet().Take(Before + 20).ToArray(),
                new byte[0],
            })
                Check.Bytes(other, Prepared(Image(other), TestMain.NewFolder()), "the file");

            string target = TestMain.NewFolder();
            Check.Equal(Outcome.Ready, Run(Image(FileWithSheet(), "Stage"), target).Outcome, "outcome");
            Check.Bytes(FileWithSheet(), File.ReadAllBytes(Path.Combine(target, Sheet.Replace("Disp", "Stage"))),
                        "a file in a folder that has no such sheet on the disc");
        }
    }
}
