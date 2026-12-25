// The whole job, the same for the window and the command line: open the source, check that it is the game, and copy it
// (or, with CheckOnly, say what a copy would have to do).
using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Threading;

namespace PrepareGame
{
    public sealed class JobResult
    {
        public Outcome Outcome { get; set; }
        public string Message { get; set; }
        public IList<string> Warnings { get; set; }
        public int Written { get; set; }
        public int Skipped { get; set; }
    }

    public sealed class Job
    {
        private const int MaxPath = 259;

        public Job()
        {
            Volume = new DiskVolume();
            ChunkSize = 1 << 20;
        }

        public string From { get; set; }  // an image file, a folder, or the default.xbe in one
        public string To { get; set; }    // a drive or folder; may be null with CheckOnly
        public bool CheckOnly { get; set; }
        public IVolume Volume { get; set; }
        public int ChunkSize { get; set; }

        // Never throws: every end is a result.
        public JobResult Run(CancellationToken cancel, Action<CopyProgress> progress)
        {
            List<string> warnings = new List<string>();
            JobResult result;
            try
            {
                result = DoRun(cancel, progress, warnings);
            }
            catch (OperationCanceledException)
            {
                result = new JobResult { Outcome = Outcome.Cancelled };
            }
            catch (PrepareException e)
            {
                result = new JobResult { Outcome = e.Outcome, Message = e.Message };
            }
            catch (Exception e)
            {
                result = new JobResult { Outcome = Outcome.UnexpectedError, Message = "Something went wrong: " + e.Message };
            }
            if (result.Outcome == Outcome.Cancelled)
                result.Message = "Cancelled. Files that are already copied stay; start again to go on.";
            result.Warnings = warnings;
            return result;
        }

        private JobResult DoRun(CancellationToken cancel, Action<CopyProgress> progress, List<string> warnings)
        {
            if (progress != null) progress(new CopyProgress { Step = CopyStep.Reading, File = "" });
            TargetLayout layout = To == null ? null : TargetLayout.For(To);
            if (layout == null && !CheckOnly)
                throw new PrepareException(Outcome.BadCommandLine, "No folder to copy to was given.");

            using (IGameSource source = GameSources.Open(From, cancel))
            {
                GameInfo game = GameCheck.Inspect(source);
                warnings.AddRange(game.Warnings);
                if (layout == null)
                    return new JobResult
                    {
                        Outcome = Outcome.Ready,
                        Message = "This is Jet Set Radio Future: " + game.FileCount + " files, "
                                  + Sizes.Text(game.TotalBytes) + ".",
                    };
                CheckApart(From, layout);

                List<CopyItem> items = Plan(source, layout);
                Copier copier = new Copier(Volume, ChunkSize, cancel, progress);
                List<CopyItem> different = copier.FindDifferent(items);
                if (CheckOnly) return CheckResult(items, different, layout);

                List<string> folders = source.Folders.Select(layout.PlaceOf).ToList();
                folders.Insert(0, layout.GameFolder);
                copier.RemoveLeftovers(items);
                copier.CheckSpace(different, folders.Count, layout.Root);
                copier.Write(different, folders);
                return new JobResult
                {
                    Outcome = Outcome.Ready,
                    Message = "Ready. The game files are in " + layout.Root + ". " + NextStep(layout),
                    Written = different.Count,
                    Skipped = items.Count - different.Count,
                };
            }
        }

        // The copy must not read what it writes.
        private static void CheckApart(string from, TargetLayout layout)
        {
            string source = File.Exists(from) && Path.GetFileName(from).Equals("default.xbe", StringComparison.OrdinalIgnoreCase)
                            ? Path.GetDirectoryName(Path.GetFullPath(from))
                            : from;
            bool targetInSource = Directory.Exists(source) && TargetLayout.IsWithin(layout.Root, source);
            if (targetInSource || TargetLayout.IsWithin(source, layout.Root))
                throw new PrepareException(Outcome.CopyFailed, "The files cannot go into the copy of the game they are "
                                           + "read from. Choose another folder.");
        }

        private List<CopyItem> Plan(IGameSource source, TargetLayout layout)
        {
            List<CopyItem> items = source.Files.Select(file => new CopyItem
            {
                Name = file.Path,
                Size = file.Size,
                Destination = layout.PlaceOf(file.Path),
                Open = () => ButtonPictures.Through(file.Path, source.OpenRead(file)),
            }).ToList();
            if (items.Any(i => i.Destination.Length + Copier.PartSuffix.Length > MaxPath))
                throw new PrepareException(Outcome.CopyFailed, "The folder's path is too long for Windows. "
                                           + "Choose a folder with a shorter path.");
            return items;
        }

        private JobResult CheckResult(List<CopyItem> items, List<CopyItem> different, TargetLayout layout)
        {
            if (different.Count > 0)
                return new JobResult
                {
                    Outcome = Outcome.NotComplete,
                    Message = "Not ready: " + different.Count + " of " + items.Count + " files are missing or different in "
                              + layout.Root + ".",
                };
            return new JobResult
            {
                Outcome = Outcome.Ready,
                Message = "Ready. All " + items.Count + " files are in " + layout.Root + ".",
                Skipped = items.Count,
            };
        }

        private static string NextStep(TargetLayout layout)
        {
            try
            {
                if (new DriveInfo(Path.GetPathRoot(layout.Root)).DriveType == DriveType.Removable)
                    return "Eject the drive in Windows before you disconnect it.";
            }
            catch (ArgumentException)
            {
                // A network path has no drive letter.
            }
            return "Copy the data folder to ux0: on your Vita.";
        }
    }
}
