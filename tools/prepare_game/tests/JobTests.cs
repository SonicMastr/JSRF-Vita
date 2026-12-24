// The whole job: from a source to the folder the Vita reads.
using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Text;
using System.Threading;

namespace PrepareGame.Tests
{
    public static class JobTests
    {
        private const string GameRoot = "data\\jsrf\\game\\";

        private sealed class FakeVolume : IVolume
        {
            public long Free = long.MaxValue / 2;

            public long FreeBytes(string folder)
            {
                return Free;
            }

            public long ClusterSize(string folder)
            {
                return 4096;
            }
        }

        private static Node[] Tree()
        {
            return new[]
            {
                Node.File("DEFAULT.XBE", GameCheckTests.Xbe()),
                Node.Folder("media",
                    Node.File("big.dat", 300000), Node.File("small.dat", 7), Node.File("zero.dat", 0),
                    Node.Folder("Empty"), Node.Folder("Sub", Node.File("x.dat", 90000))),
            };
        }

        private static readonly string[] Written =
        {
            "default.xbe", "Media\\big.dat", "Media\\small.dat", "Media\\zero.dat", "Media\\Sub\\x.dat",
        };

        private static string Image()
        {
            return ImageBuilder.Build(Tree()).Write(TestMain.NewFolder());
        }

        private static Job NewJob(string from, string to)
        {
            return new Job { From = from, To = to, Volume = new FakeVolume(), ChunkSize = 4096 };
        }

        private static JobResult Run(Job job)
        {
            return job.Run(CancellationToken.None, null);
        }

        private static void CheckReady(JobResult result)
        {
            Check.Equal(Outcome.Ready, result.Outcome, "outcome of <" + result.Message + ">");
        }

        private static void CheckCopied(string target)
        {
            Check.Bytes(GameCheckTests.Xbe(), File.ReadAllBytes(Path.Combine(target, GameRoot + "default.xbe")), "xbe");
            Check.Bytes(Node.Pattern("big.dat", 300000),
                        File.ReadAllBytes(Path.Combine(target, GameRoot + "Media\\big.dat")), "big.dat");
            Check.Bytes(Node.Pattern("x.dat", 90000),
                        File.ReadAllBytes(Path.Combine(target, GameRoot + "Media\\Sub\\x.dat")), "x.dat");
            Check.Equal(0L, new FileInfo(Path.Combine(target, GameRoot + "Media\\zero.dat")).Length, "zero.dat");
            Check.True(Directory.Exists(Path.Combine(target, GameRoot + "Media\\Empty")), "the empty folder is there");
            Check.Equal(Written.Length, Directory.GetFiles(Path.Combine(target, "data"), "*", SearchOption.AllDirectories)
                                                 .Count(f => !f.EndsWith("bank.jet2gxm")), "number of files");
        }

        [Test]
        public static void CopiesTheGameIntoTheLayoutThePortReads()
        {
            string target = TestMain.NewFolder();
            JobResult result = Run(NewJob(Image(), target));
            CheckReady(result);
            CheckCopied(target);
            Check.Equal(5, result.Written, "written");
            Check.Equal(0, result.Skipped, "skipped");
            Check.Equal("default.xbe", Path.GetFileName(Directory.GetFiles(Path.Combine(target, GameRoot))[0]),
                        "the name the port asks for");
            Check.True(Directory.GetDirectories(Path.Combine(target, GameRoot))[0].EndsWith("\\Media"), "Media");
        }

        [Test]
        public static void SaysThatTheShaderBankIsMissing()
        {
            JobResult result = Run(NewJob(Image(), TestMain.NewFolder()));
            Check.Contains("bank.jet2gxm", result.Note, "note");
        }

        private static string Bank()
        {
            string path = Path.Combine(TestMain.NewFolder(), "my bank.jet2gxm");
            byte[] bytes = Node.Pattern("bank", 5000);
            Encoding.ASCII.GetBytes("JET2GXMB").CopyTo(bytes, 0);
            File.WriteAllBytes(path, bytes);
            return path;
        }

        [Test]
        public static void CopiesTheShaderBankBesideTheGame()
        {
            string target = TestMain.NewFolder(), bank = Bank();
            Job job = NewJob(Image(), target);
            job.Bank = bank;
            JobResult result = Run(job);
            CheckReady(result);
            Check.Equal(null, result.Note, "nothing is missing");
            Check.Bytes(File.ReadAllBytes(bank), File.ReadAllBytes(Path.Combine(target, "data\\jsrf\\bank.jet2gxm")),
                        "bank");
            // A bank that is on the card already is not missing either.
            Check.Equal(null, Run(NewJob(job.From, target)).Note, "note of the second run");
        }

        [Test]
        public static void RefusesAShaderBankThatIsNone()
        {
            string target = TestMain.NewFolder();
            Job job = NewJob(Image(), target);
            job.Bank = Path.Combine(TestMain.NewFolder(), "bank.jet2gxm");
            File.WriteAllText(job.Bank, "something else");
            Check.Equal(Outcome.BadSource, Run(job).Outcome, "outcome");
            job.Bank = Path.Combine(target, "not there");
            Check.Equal(Outcome.BadSource, Run(job).Outcome, "outcome of a missing bank");
            Check.True(!Directory.Exists(Path.Combine(target, "data")), "nothing was written");
        }

        [Test]
        public static void SkipsWhatIsThereAndRewritesWhatDiffers()
        {
            string target = TestMain.NewFolder(), image = Image();
            CheckReady(Run(NewJob(image, target)));
            JobResult again = Run(NewJob(image, target));
            CheckReady(again);
            Check.Equal(0, again.Written, "written again");
            Check.Equal(5, again.Skipped, "skipped");

            string big = Path.Combine(target, GameRoot + "Media\\big.dat");
            byte[] bytes = File.ReadAllBytes(big);
            bytes[200000] ^= 1;
            File.WriteAllBytes(big, bytes);
            File.Delete(Path.Combine(target, GameRoot + "Media\\small.dat"));
            File.WriteAllBytes(Path.Combine(target, GameRoot + "default.xbe"), new byte[3]);
            string leftover = Path.Combine(target, GameRoot + "Media\\Sub\\x.dat" + Copier.PartSuffix);
            File.WriteAllBytes(leftover, new byte[100]);
            string strange = Path.Combine(target, GameRoot + "mine.txt");
            File.WriteAllText(strange, "not from the disc");

            JobResult third = Run(NewJob(image, target));
            CheckReady(third);
            Check.Equal(3, third.Written, "written");
            Check.Equal(2, third.Skipped, "skipped");
            Check.True(!File.Exists(leftover), "the half file of an earlier run is gone");
            Check.True(File.Exists(strange), "a file the program did not write stays");
            File.Delete(strange);
            CheckCopied(target);
        }

        [Test]
        public static void StopsBeforeWritingWhenThereIsNoRoom()
        {
            string target = TestMain.NewFolder();
            Job job = NewJob(Image(), target);
            job.Volume = new FakeVolume { Free = 100000 };
            JobResult result = Run(job);
            Check.Equal(Outcome.NoSpace, result.Outcome, "outcome");
            Check.Contains("free", result.Message, "message");
            Check.True(!Directory.Exists(Path.Combine(target, "data")), "nothing was written");
        }

        [Test]
        public static void CountsTheRoomOfFilesItReplaces()
        {
            string target = TestMain.NewFolder(), image = Image();
            CheckReady(Run(NewJob(image, target)));
            File.WriteAllBytes(Path.Combine(target, GameRoot + "Media\\small.dat"), new byte[7]);
            Job job = NewJob(image, target);
            job.Volume = new FakeVolume { Free = 2 << 20 };
            CheckReady(Run(job));
        }

        [Test]
        public static void StopsInTheMiddleAndGoesOnLater()
        {
            string target = TestMain.NewFolder(), image = Image();
            CancellationTokenSource cancel = new CancellationTokenSource();
            JobResult result = NewJob(image, target).Run(cancel.Token, progress =>
            {
                if (progress.Step == CopyStep.Copying && progress.File.EndsWith("big.dat") && progress.StepDone > 50000)
                    cancel.Cancel();
            });
            Check.Equal(Outcome.Cancelled, result.Outcome, "outcome");
            foreach (string file in Directory.GetFiles(target, "*", SearchOption.AllDirectories))
                Check.True(!file.EndsWith(Copier.PartSuffix), "no half file is left: " + file);
            Check.True(!File.Exists(Path.Combine(target, GameRoot + "Media\\big.dat")), "big.dat is not there");

            JobResult again = Run(NewJob(image, target));
            CheckReady(again);
            CheckCopied(target);
            Check.Equal(5, again.Written + again.Skipped, "all files");
        }

        [Test]
        public static void ReportsProgressThatOnlyGrowsAndEndsFull()
        {
            double last = 0;
            List<CopyStep> steps = new List<CopyStep>();
            JobResult result = NewJob(Image(), TestMain.NewFolder()).Run(CancellationToken.None, progress =>
            {
                Check.True(progress.Overall >= last - 1e-9 && progress.Overall <= 1 + 1e-9,
                           "progress " + progress.Overall + " after " + last);
                last = progress.Overall;
                if (steps.Count == 0 || steps[steps.Count - 1] != progress.Step) steps.Add(progress.Step);
            });
            CheckReady(result);
            Check.True(Math.Abs(last - 1) < 1e-9, "ends at 1, not " + last);
            Check.Equal("Reading|Copying|Checking", string.Join("|", steps.Select(s => s.ToString())), "steps");
        }

        [Test]
        public static void NoticesAFileThatWasNotWrittenAsRead()
        {
            string target = TestMain.NewFolder();
            string small = Path.Combine(target, GameRoot + "Media\\small.dat");
            bool spoiled = false;
            JobResult result = NewJob(Image(), target).Run(CancellationToken.None, progress =>
            {
                if (progress.Step != CopyStep.Checking || spoiled) return;
                File.WriteAllBytes(small, new byte[7]);
                spoiled = true;
            });
            Check.Equal(Outcome.CopyFailed, result.Outcome, "outcome");
            Check.Contains("Media\\small.dat", result.Message, "message");
        }

        [Test]
        public static void SaysWhichFileCouldNotBeWritten()
        {
            string target = TestMain.NewFolder();
            Directory.CreateDirectory(Path.Combine(target, GameRoot + "Media\\small.dat"));
            JobResult result = Run(NewJob(Image(), target));
            Check.Equal(Outcome.CopyFailed, result.Outcome, "outcome");
            Check.Contains("small.dat", result.Message, "message");
        }

        [Test]
        public static void ChecksWithoutWriting()
        {
            string target = TestMain.NewFolder(), image = Image();
            Job check = NewJob(image, null);
            check.CheckOnly = true;
            JobResult result = Run(check);
            CheckReady(result);
            Check.Contains("5 files", result.Message, "message");

            check.To = target;
            result = Run(check);
            Check.Equal(Outcome.NotComplete, result.Outcome, "outcome on an empty target");
            Check.Contains("5 of 5", result.Message, "message");
            Check.Equal(0, Directory.GetFileSystemEntries(target).Length, "nothing was written");

            CheckReady(Run(NewJob(image, target)));
            CheckReady(Run(check));
        }

        [Test]
        public static void CarriesTheWarningsAndTheWrongGame()
        {
            string europe = ImageBuilder.Build(GameCheckTests.Game(GameCheckTests.Xbe(region: 4)))
                                        .Write(TestMain.NewFolder());
            JobResult result = Run(NewJob(europe, TestMain.NewFolder()));
            CheckReady(result);
            Check.Equal(1, result.Warnings.Count, "warnings");

            string other = ImageBuilder.Build(GameCheckTests.Game(GameCheckTests.Xbe(title: 1)))
                                       .Write(TestMain.NewFolder());
            string target = TestMain.NewFolder();
            Check.Equal(Outcome.WrongGame, Run(NewJob(other, target)).Outcome, "outcome");
            Check.Equal(0, Directory.GetFileSystemEntries(target).Length, "nothing was written");
        }

        [Test]
        public static void RefusesATargetInsideTheSource()
        {
            string folder = TestMain.NewFolder();
            SourceTests.WriteFolder(folder, Tree());
            Job job = NewJob(folder, Path.Combine(folder, "out"));
            Check.Equal(Outcome.CopyFailed, Run(job).Outcome, "outcome");
            Check.True(!Directory.Exists(Path.Combine(folder, "out")), "nothing was written");

            string target = TestMain.NewFolder();
            CheckReady(Run(NewJob(folder, target)));
            job = NewJob(Path.Combine(target, "data\\jsrf\\game"), target);
            Check.Equal(Outcome.CopyFailed, Run(job).Outcome, "the source is the target");
        }

        [Test]
        public static void PutsTheFilesUnderDataJsrf()
        {
            Check.Equal("E:\\data\\jsrf", TargetLayout.For("E:\\").Root, "a drive");
            Check.Equal("E:\\data\\jsrf", TargetLayout.For("E:").Root, "a drive without a slash");
            Check.Equal("C:\\x\\data\\jsrf", TargetLayout.For("C:\\x").Root, "a folder");
            Check.Equal("C:\\x\\data\\jsrf", TargetLayout.For("C:\\x\\data\\").Root, "a data folder");
            Check.Equal("C:\\x\\Data\\JSRF", TargetLayout.For("C:\\x\\Data\\JSRF").Root, "the folder itself");
            Check.Equal("C:\\x\\jsrf\\data\\jsrf", TargetLayout.For("C:\\x\\jsrf").Root, "another jsrf folder");
        }
    }
}
