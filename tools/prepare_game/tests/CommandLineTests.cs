// The command line that tests and scripts use: its options, output and exit codes.
using System;
using System.IO;
using System.Threading;

namespace PrepareGame.Tests
{
    public static class CommandLineTests
    {
        private static int Run(out string output, params string[] args)
        {
            StringWriter writer = new StringWriter();
            int code = CommandLine.Run(args, writer, CancellationToken.None);
            output = writer.ToString();
            return code;
        }

        private static string Image(byte[] xbe)
        {
            return ImageBuilder.Build(GameCheckTests.Game(xbe)).Write(TestMain.NewFolder());
        }

        [Test]
        public static void CopiesAndThenFindsItReady()
        {
            string image = Image(GameCheckTests.Xbe()), target = TestMain.NewFolder(), output;
            Check.Equal(8, Run(out output, "--from", image, "--to", target, "--check"), "nothing there yet: " + output);
            Check.Equal(0, Run(out output, "--from", image, "--to", target), output);
            Check.Contains("Ready", output, "output");
            // A finished job has nothing more to ask for: its count of files is the last thing it says.
            Check.True(output.TrimEnd().EndsWith("were there already."), "nothing after the count: " + output);
            Check.True(File.Exists(Path.Combine(target, "data\\jsrf\\game\\default.xbe")), "copied");
            Check.Equal(0, Run(out output, "--check", "--to", target, "--from", image), output);
            Check.True(output.TrimEnd().EndsWith("\\data\\jsrf."), "nothing after the result: " + output);
            Check.Equal(0, Run(out output, "--from", image, "--check"), "the source alone: " + output);
        }

        [Test]
        public static void GivesEachKindOfFailureItsExitCode()
        {
            string target = TestMain.NewFolder(), output;
            Check.Equal(3, Run(out output, "--from", Path.Combine(target, "no.iso"), "--to", target), output);
            Check.Contains("no.iso", output, "output");
            Check.Equal(4, Run(out output, "--from", Image(GameCheckTests.Xbe(title: 1)), "--to", target), output);
        }

        [Test]
        public static void SaysTheWarnings()
        {
            string output;
            Check.Equal(0, Run(out output, "--from", Image(GameCheckTests.Xbe(region: 2)), "--check"), output);
            Check.Contains("warning:", output, "output");
        }

        [Test]
        public static void RefusesAWrongCommandLine()
        {
            foreach (string[] args in new[]
            {
                new[] { "--to", "x" },
                new[] { "--from", "x" },
                new[] { "--from" },
                new[] { "--from", "x", "--to", "y", "--unknown" },
                new[] { "--from", "x", "--from", "y", "--to", "z" },
                new[] { "--from", "x", "--to", "--check" },
                new[] { "x" },
            })
            {
                string output;
                Check.Equal(2, Run(out output, args), string.Join(" ", args));
                Check.Contains("--from", output, "usage for " + string.Join(" ", args));
            }
        }

        // The port's package holds its shaders, so there is no file of them to hand over.
        [Test]
        public static void RefusesTheBankOption()
        {
            string output;
            Check.Equal(2, Run(out output, "--from", "x", "--to", "y", "--bank", "z"), output);
            Check.Contains("Unknown option: --bank", output, "output");
        }

        [Test]
        public static void ExplainsItself()
        {
            string output;
            Check.Equal(0, Run(out output, "--help"), "help");
            Check.Contains("--check", output, "usage");
        }
    }
}
