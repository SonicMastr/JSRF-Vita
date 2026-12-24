// Telling the right game from anything else, with invented executables.
using System;
using System.IO;
using System.Text;
using System.Threading;

namespace PrepareGame.Tests
{
    public static class GameCheckTests
    {
        public const uint GameTitle = 0x5345000A;

        // An executable with only what is looked at: the header, the certificate and one section that reaches the end.
        public static byte[] Xbe(uint title = GameTitle, uint region = 1, string name = "Invented Game")
        {
            byte[] xbe = new byte[0x2000];
            Encoding.ASCII.GetBytes("XBEH").CopyTo(xbe, 0);
            Put(xbe, 0x104, 0x10000);      // base address
            Put(xbe, 0x108, 0x1000);       // size of the headers
            Put(xbe, 0x118, 0x10178);      // certificate
            Put(xbe, 0x11C, 1);            // section count
            Put(xbe, 0x120, 0x10400);      // section headers
            Put(xbe, 0x178, 0x1D0);        // certificate: its size
            Put(xbe, 0x180, title);
            Encoding.Unicode.GetBytes(name).CopyTo(xbe, 0x184);
            Put(xbe, 0x178 + 0xA0, region);
            Put(xbe, 0x400 + 0x0C, 0x1000);  // the section's place in the file
            Put(xbe, 0x400 + 0x10, 0x1000);  // and its size
            return xbe;
        }

        private static void Put(byte[] bytes, int at, uint value)
        {
            BitConverter.GetBytes(value).CopyTo(bytes, at);
        }

        public static Node[] Game(byte[] xbe)
        {
            return new[] { Node.File("default.xbe", xbe), Node.Folder("Media", Node.File("a.dat", 1000)) };
        }

        private static GameInfo Inspect(params Node[] tree)
        {
            string path = ImageBuilder.Build(tree).Write(TestMain.NewFolder());
            using (IGameSource source = GameSources.Open(path, CancellationToken.None)) return GameCheck.Inspect(source);
        }

        [Test]
        public static void AcceptsTheGame()
        {
            GameInfo game = Inspect(Game(Xbe()));
            Check.Equal("Invented Game", game.Title, "title");
            Check.Equal(2, game.FileCount, "files");
            Check.Equal(0x2000L + 1000L, game.TotalBytes, "bytes");
            Check.Equal(0, game.Warnings.Count, "warnings");
        }

        [Test]
        public static void FindsTheNamesInAnyCase()
        {
            GameInfo game = Inspect(Node.File("DEFAULT.XBE", Xbe()), Node.Folder("media", Node.File("a.dat", 1)));
            Check.Equal(2, game.FileCount, "files");
        }

        [Test]
        public static void WarnsAboutAnotherRegion()
        {
            GameInfo game = Inspect(Game(Xbe(region: 4)));
            Check.Equal(1, game.Warnings.Count, "warnings");
            Check.Contains("NTSC-U", game.Warnings[0], "warning");
        }

        [Test]
        public static void RefusesAnotherGame()
        {
            string message = Check.Fails(Outcome.WrongGame,
                                         () => Inspect(Game(Xbe(title: 0x4D530004, name: "Another Game"))));
            Check.Contains("Another Game", message, "message");
            Check.Contains("Jet Set Radio Future", message, "message");
        }

        [Test]
        public static void RefusesAnExecutableThatIsNone()
        {
            byte[] xbe = Xbe();
            xbe[0] = (byte)'M';
            Check.Contains("default.xbe", Check.Fails(Outcome.BadSource, () => Inspect(Game(xbe))), "message");
            Check.Fails(Outcome.BadSource, () => Inspect(Game(new byte[10])));
            Check.Fails(Outcome.BadSource, () => Inspect(Game(new byte[0])));
        }

        [Test]
        public static void RefusesAnExecutableWithOffsetsThatLeadNowhere()
        {
            byte[] certificate = Xbe();
            BitConverter.GetBytes(0xFFFFFFF0u).CopyTo(certificate, 0x118);
            Check.Fails(Outcome.BadSource, () => Inspect(Game(certificate)));
            byte[] baseAddress = Xbe();
            BitConverter.GetBytes(0x400000u).CopyTo(baseAddress, 0x104);
            Check.Fails(Outcome.BadSource, () => Inspect(Game(baseAddress)));
            byte[] sections = Xbe();
            BitConverter.GetBytes(0x10000000u).CopyTo(sections, 0x11C);
            Check.Fails(Outcome.BadSource, () => Inspect(Game(sections)));
        }

        [Test]
        public static void RefusesACutExecutable()
        {
            byte[] xbe = Xbe();
            Array.Resize(ref xbe, 0x1800);
            Check.Contains("cut", Check.Fails(Outcome.BadSource, () => Inspect(Game(xbe))), "message");
        }

        [Test]
        public static void RefusesADiscWithoutTheExecutable()
        {
            Check.Contains("default.xbe",
                           Check.Fails(Outcome.WrongGame, () => Inspect(Node.Folder("Media", Node.File("a", 1)))), "message");
        }

        // Such a folder is what a broken-off copy leaves; its names would also collide with the temporary ones.
        [Test]
        public static void RefusesAHalfCopiedSource()
        {
            string message = Check.Fails(Outcome.BadSource, () => Inspect(
                Node.File("default.xbe", Xbe()), Node.Folder("Media", Node.File("a.dat" + Copier.PartSuffix, 5))));
            Check.Contains("a.dat", message, "message");
        }

        [Test]
        public static void RefusesAGameWithoutItsMedia()
        {
            Check.Contains("Media", Check.Fails(Outcome.BadSource, () => Inspect(Node.File("default.xbe", Xbe()))),
                           "message");
        }
    }
}
