// The command line, for tests and scripts:
//   PrepareGame.exe --from <image or folder> --to <folder> [--bank <file>] [--check]
// The exit code is the job's Outcome (Failure.cs, README.md).
using System;
using System.Collections.Generic;
using System.IO;
using System.Threading;

namespace PrepareGame
{
    public static class CommandLine
    {
        private const string Usage =
            "Usage: PrepareGame.exe --from <image or folder> --to <folder> [--bank <bank.jet2gxm>] [--check]\n"
            + "  --from   your own disc image (.iso) or the folder extracted from it\n"
            + "  --to     the drive or folder to write data\\jsrf into\n"
            + "  --bank   the shader bank to copy beside the game\n"
            + "  --check  write nothing: check the source, and with --to what is in the target\n"
            + "Without options the window opens.";

        public static int Run(string[] args, TextWriter output, CancellationToken cancel)
        {
            if (args.Length == 1 && (args[0] == "--help" || args[0] == "-h" || args[0] == "/?"))
            {
                output.WriteLine(Usage);
                return 0;
            }
            string problem;
            Job job = Parse(args, out problem);
            if (job == null)
            {
                output.WriteLine(problem);
                output.WriteLine(Usage);
                return (int)Outcome.BadCommandLine;
            }

            Progress progress = new Progress(output);
            JobResult result = job.Run(cancel, progress.Show);
            foreach (string warning in result.Warnings) output.WriteLine("warning: " + warning);
            output.WriteLine(result.Message);
            if (result.Outcome == Outcome.Ready && !job.CheckOnly)
                output.WriteLine(result.Written + " file(s) written, " + result.Skipped + " were there already.");
            if (result.Note != null) output.WriteLine(result.Note);
            return (int)result.Outcome;
        }

        // The job the options describe, or null and what is wrong with them.
        private static Job Parse(string[] args, out string problem)
        {
            Dictionary<string, string> values = new Dictionary<string, string>();
            bool check = false;
            problem = null;
            for (int i = 0; i < args.Length; i++)
            {
                string option = args[i];
                if (option == "--check")
                {
                    check = true;
                    continue;
                }
                if (option != "--from" && option != "--to" && option != "--bank")
                {
                    problem = "Unknown option: " + option;
                    return null;
                }
                if (i + 1 >= args.Length || args[i + 1].StartsWith("--") || args[i + 1].Length == 0)
                {
                    problem = option + " needs a value.";
                    return null;
                }
                if (values.ContainsKey(option))
                {
                    problem = option + " is given twice.";
                    return null;
                }
                values[option] = args[++i];
            }

            string from, to, bank;
            values.TryGetValue("--from", out from);
            values.TryGetValue("--to", out to);
            values.TryGetValue("--bank", out bank);
            if (from == null) problem = "--from is missing.";
            else if (to == null && !check) problem = "--to is missing.";
            return problem != null ? null : new Job { From = from, To = to, Bank = bank, CheckOnly = check };
        }

        // A line when a step begins and at every further tenth of the whole.
        private sealed class Progress
        {
            private readonly TextWriter output;
            private CopyStep? step;
            private int tenths;

            public Progress(TextWriter output)
            {
                this.output = output;
            }

            public void Show(CopyProgress progress)
            {
                int now = (int)(progress.Overall * 10);
                if (progress.Step == step && now == tenths) return;
                step = progress.Step;
                tenths = now;
                output.WriteLine(progress.Step + " " + (now * 10) + "%");
            }
        }
    }
}
