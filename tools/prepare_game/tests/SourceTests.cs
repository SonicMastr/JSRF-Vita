// The two sources of game files: a disc image and a folder.
using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Text;
using System.Threading;

namespace PrepareGame.Tests
{
    public static class SourceTests
    {
        // A tree with enough names for entries on both sides, nested folders, an empty file and an empty folder.
        private static Node[] Tree()
        {
            return new[]
            {
                Node.File("default.xbe", 5000),
                Node.Folder("Media",
                    Node.File("a.dat", 10), Node.File("b.dat", 2048), Node.File("c.dat", 2049), Node.File("d.dat", 0),
                    Node.File("e.dat", 1), Node.File("f.dat", 70000), Node.File("g.dat", 4096),
                    Node.Folder("Empty"),
                    Node.Folder("Deep", Node.Folder("Deeper", Node.File("z.bin", 123)))),
            };
        }

        private static readonly string[] TreeFiles =
        {
            "default.xbe", "Media\\a.dat", "Media\\b.dat", "Media\\c.dat", "Media\\d.dat", "Media\\e.dat",
            "Media\\f.dat", "Media\\g.dat", "Media\\Deep\\Deeper\\z.bin",
        };

        private static readonly string[] TreeFolders = { "Media", "Media\\Deep", "Media\\Deep\\Deeper", "Media\\Empty" };

        private static IGameSource Open(string path)
        {
            return GameSources.Open(path, CancellationToken.None);
        }

        private static byte[] ReadAll(IGameSource source, SourceFile file)
        {
            using (Stream stream = source.OpenRead(file))
            {
                MemoryStream all = new MemoryStream();
                stream.CopyTo(all);
                return all.ToArray();
            }
        }

        private static void CheckTree(IGameSource source)
        {
            Check.Equal(string.Join("|", TreeFiles.OrderBy(p => p, StringComparer.OrdinalIgnoreCase)),
                        string.Join("|", source.Files.Select(f => f.Path).OrderBy(p => p, StringComparer.OrdinalIgnoreCase)),
                        "files");
            Check.Equal(string.Join("|", TreeFolders),
                        string.Join("|", source.Folders.OrderBy(p => p, StringComparer.OrdinalIgnoreCase)), "folders");
            foreach (SourceFile file in source.Files)
            {
                string name = file.Path.Substring(file.Path.LastIndexOf('\\') + 1);
                long length = file.Size;
                Check.Bytes(Node.Pattern(name, (int)length), ReadAll(source, file), file.Path);
            }
            Check.Equal(70000L, source.Files.Single(f => f.Path == "Media\\f.dat").Size, "size of f.dat");
            Check.Equal(0L, source.Files.Single(f => f.Path == "Media\\d.dat").Size, "size of d.dat");
        }

        private static string Image(Node[] tree)
        {
            return ImageBuilder.Build(tree).Write(TestMain.NewFolder());
        }

        [Test]
        public static void ReadsAPlainImage()
        {
            using (IGameSource source = Open(Image(Tree()))) CheckTree(source);
        }

        [Test]
        public static void ReadsAFullDiscImage()
        {
            foreach (long offset in new long[] { 0x18300000, 0x0FD90000, 0x02080000 })
            {
                string path = ImageBuilder.Build(Tree()).Write(TestMain.NewFolder(), offset);
                using (IGameSource source = Open(path)) CheckTree(source);
                File.Delete(path);
            }
        }

        [Test]
        public static void ReadsAFolder()
        {
            string folder = TestMain.NewFolder();
            WriteFolder(folder, Tree());
            using (IGameSource source = Open(folder)) CheckTree(source);
        }

        public static void WriteFolder(string folder, IEnumerable<Node> nodes)
        {
            Directory.CreateDirectory(folder);
            foreach (Node node in nodes)
            {
                string path = Path.Combine(folder, node.Name);
                if (node.Children != null) WriteFolder(path, node.Children);
                else File.WriteAllBytes(path, node.Content);
            }
        }

        [Test]
        public static void ChoosingTheXbeTakesItsFolder()
        {
            string folder = TestMain.NewFolder();
            WriteFolder(folder, Tree());
            using (IGameSource source = Open(Path.Combine(folder, "default.xbe"))) CheckTree(source);
        }

        [Test]
        public static void RefusesAPathThatIsNotThere()
        {
            Check.Fails(Outcome.BadSource, () => Open(Path.Combine(TestMain.NewFolder(), "nothing.iso")));
        }

        [Test]
        public static void RefusesAnEntryThatPointsBackAtItself()
        {
            BuiltImage built = ImageBuilder.Build(Tree());
            // The table's first entry is the tree's root (offset 0 means "none"), so take another one.
            int entry = built.Entries["Media\\c.dat"];
            Check.True(entry % 2048 != 0, "c.dat is not the tree's root");
            built.Set16(entry + BuiltImage.Right, entry % 2048 / 4);
            string message = Check.Fails(Outcome.BadSource, () => Open(built.Write(TestMain.NewFolder())));
            Check.Contains("damaged", message, "message");
        }

        [Test]
        public static void RefusesAFolderInsideItself()
        {
            BuiltImage built = ImageBuilder.Build(Tree());
            built.Set32(built.Entries["Media\\Deep"] + BuiltImage.Sector, (uint)built.RootSector);
            built.Set32(built.Entries["Media\\Deep"] + BuiltImage.Size, 2048);
            Check.Contains("damaged",
                           Check.Fails(Outcome.BadSource, () => Open(built.Write(TestMain.NewFolder()))), "message");
        }

        [Test]
        public static void RefusesAPointerPastItsTable()
        {
            BuiltImage built = ImageBuilder.Build(Tree());
            built.Set16(built.Entries["default.xbe"] + BuiltImage.Right, 0x3000);
            Check.Contains("damaged",
                           Check.Fails(Outcome.BadSource, () => Open(built.Write(TestMain.NewFolder()))), "message");
        }

        [Test]
        public static void NamesTheFilesPastTheEndOfTheImage()
        {
            BuiltImage built = ImageBuilder.Build(Tree());
            built.Set32(built.Entries["Media\\f.dat"] + BuiltImage.Sector, 0x7FFFFFFF);
            built.Set32(built.Entries["Media\\a.dat"] + BuiltImage.Size, 0xFFFFFFFF);
            string message = Check.Fails(Outcome.BadSource, () => Open(built.Write(TestMain.NewFolder())));
            Check.Contains("cut", message, "message");
            Check.Contains("Media\\f.dat", message, "message");
            Check.Contains("Media\\a.dat", message, "message");
        }

        [Test]
        public static void RefusesACutImage()
        {
            BuiltImage built = ImageBuilder.Build(Tree());
            Array.Resize(ref built.Partition, built.Partition.Length - 6000);
            Check.Contains("cut",
                           Check.Fails(Outcome.BadSource, () => Open(built.Write(TestMain.NewFolder()))), "message");
        }

        [Test]
        public static void RefusesAFolderTablePastTheEnd()
        {
            BuiltImage built = ImageBuilder.Build(Tree());
            built.Set32(built.Entries["Media"] + BuiltImage.Sector, 0x7FFFFFFF);
            Check.Contains("cut",
                           Check.Fails(Outcome.BadSource, () => Open(built.Write(TestMain.NewFolder()))), "message");
        }

        [Test]
        public static void RefusesNamesThatWouldLeaveTheFolder()
        {
            foreach (string name in new[] { "..", ".", "..\\evil", "a/b", "c:d", "CON", "nul.txt", "COM1", "end.", "end ",
                                            "a*b", "a\u0001b" })
            {
                BuiltImage built = ImageBuilder.Build(Node.File("default.xbe", 10), Node.Folder("Media",
                                                       Node.File(name, 10)));
                string message = Check.Fails(Outcome.BadSource, () => Open(built.Write(TestMain.NewFolder())));
                Check.Contains("name", message, "message for <" + name + ">");
            }
        }

        [Test]
        public static void RefusesTwoNamesThatDifferOnlyInCase()
        {
            BuiltImage built = ImageBuilder.Build(Node.File("default.xbe", 10),
                                                  Node.Folder("Media", Node.File("aaaa", 10), Node.File("aaab", 10)));
            int entry = built.Entries["Media\\aaab"];
            Encoding.ASCII.GetBytes("AAAA").CopyTo(built.Partition, entry + 14);
            Check.Fails(Outcome.BadSource, () => Open(built.Write(TestMain.NewFolder())));
        }

        [Test]
        public static void SaysThatAFileIsNotAnImage()
        {
            string path = Path.Combine(TestMain.NewFolder(), "random.iso");
            File.WriteAllBytes(path, Node.Pattern("random", 200000));
            Check.Contains("Xbox", Check.Fails(Outcome.BadSource, () => Open(path)), "message");
        }

        [Test]
        public static void SaysThatAnImageIsCompressed()
        {
            foreach (string magic in new[] { "CISO", "PK\u0003\u0004", "Rar!", "MComprHD" })
            {
                string path = Path.Combine(TestMain.NewFolder(), "packed.iso");
                byte[] bytes = Node.Pattern("packed", 100000);
                for (int i = 0; i < magic.Length; i++) bytes[i] = (byte)magic[i];
                File.WriteAllBytes(path, bytes);
                Check.Contains("compressed", Check.Fails(Outcome.BadSource, () => Open(path)), "message");
            }
        }

        [Test]
        public static void SaysThatAPcDriveReadsOnlyTheVideoPart()
        {
            string path = Path.Combine(TestMain.NewFolder(), "video.iso");
            byte[] bytes = new byte[100000];
            Encoding.ASCII.GetBytes("CD001").CopyTo(bytes, 16 * 2048 + 1);
            File.WriteAllBytes(path, bytes);
            Check.Contains("video", Check.Fails(Outcome.BadSource, () => Open(path)), "message");
        }

        [Test]
        public static void StopsWhenCancelled()
        {
            CancellationTokenSource cancel = new CancellationTokenSource();
            cancel.Cancel();
            string path = Image(Tree());
            Check.Fails(Outcome.Cancelled, () => GameSources.Open(path, cancel.Token));
        }
    }
}
