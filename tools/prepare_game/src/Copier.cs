// Copies files so that a broken copy can go on: it finds out which files are already there and whole, writes each
// other one under a temporary name that it renames when the file is complete, and at the end reads back what it wrote
// and compares it with what it read. It deletes only its own temporary files.
using System;
using System.Collections.Generic;
using System.ComponentModel;
using System.IO;
using System.Linq;
using System.Runtime.InteropServices;
using System.Security.Cryptography;
using System.Threading;

namespace PrepareGame
{
    public enum CopyStep
    {
        Reading,    // the source's file list
        Comparing,  // with files that are on the target already
        Copying,
        Checking,   // reading back what was written
    }

    public sealed class CopyProgress
    {
        public CopyStep Step { get; set; }
        public string File { get; set; }
        public long StepDone { get; set; }
        public long StepTotal { get; set; }
        public double Overall { get; set; }  // 0 to 1, never goes down
    }

    public sealed class CopyItem
    {
        public string Name { get; set; }  // shown to the user
        public long Size { get; set; }
        public string Destination { get; set; }
        public Func<Stream> Open { get; set; }
    }

    public sealed class Copier
    {
        public const string PartSuffix = ".jsrf-part";
        private const long Margin = 1 << 20;  // for folders and the file system's own records

        private readonly IVolume volume;
        private readonly byte[] buffer;
        private readonly CancellationToken cancel;
        private readonly Action<CopyProgress> progress;
        private long total, done, stepDone, stepTotal;
        private double reported;

        public Copier(IVolume volume, int chunkSize, CancellationToken cancel, Action<CopyProgress> progress)
        {
            this.volume = volume;
            this.buffer = new byte[chunkSize];
            this.cancel = cancel;
            this.progress = progress;
        }

        // The items whose destination does not already hold the same bytes.
        public List<CopyItem> FindDifferent(IList<CopyItem> items)
        {
            total = 2 * items.Sum(i => i.Size);  // every byte is written and read back
            stepTotal = items.Where(HasSameSize).Sum(i => i.Size);
            stepDone = 0;
            List<CopyItem> different = new List<CopyItem>();
            foreach (CopyItem item in items)
            {
                if (!HasSameSize(item))
                {
                    different.Add(item);
                    continue;
                }
                Report(CopyStep.Comparing, item.Name, 0);
                byte[] wanted = HashSource(item);
                if (HashFile(item).SequenceEqual(wanted)) done += 2 * item.Size;
                else different.Add(item);
            }
            return different;
        }

        private bool HasSameSize(CopyItem item)
        {
            FileInfo file = new FileInfo(item.Destination);
            return file.Exists && file.Length == item.Size;
        }

        // Half files of a run that was broken off.
        public void RemoveLeftovers(IList<CopyItem> items)
        {
            foreach (CopyItem item in items)
                if (File.Exists(item.Destination + PartSuffix)) TryDelete(item.Destination + PartSuffix);
        }

        // Stops before anything is written when the files will not fit. A file being replaced is there until its
        // successor is whole, so the most room is needed at some point on the way.
        public void CheckSpace(IList<CopyItem> items, int folderCount, string root)
        {
            if (items.Count == 0) return;
            long cluster = volume.ClusterSize(root);
            long extra = 0, peak = 0;
            foreach (CopyItem item in items)
            {
                extra += RoundUp(item.Size, cluster);
                peak = Math.Max(peak, extra);
                FileInfo old = new FileInfo(item.Destination);
                if (old.Exists) extra -= RoundUp(old.Length, cluster);
            }
            long needed = peak + folderCount * cluster + Margin;
            long free = volume.FreeBytes(root);
            if (needed > free)
                throw new PrepareException(Outcome.NoSpace, "Not enough free space: " + Sizes.Text(needed)
                                           + " is needed, " + Sizes.Text(free) + " is free on " + Path.GetPathRoot(root) + ".");
        }

        private static long RoundUp(long size, long unit)
        {
            return (size + unit - 1) / unit * unit;
        }

        public void Write(IList<CopyItem> items, IEnumerable<string> folders)
        {
            foreach (string folder in folders) MakeFolder(folder);

            stepTotal = items.Sum(i => i.Size);
            stepDone = 0;
            List<byte[]> written = new List<byte[]>();
            foreach (CopyItem item in items) written.Add(CopyOne(item));

            stepDone = 0;
            List<string> wrong = new List<string>();
            for (int i = 0; i < items.Count; i++)
            {
                Report(CopyStep.Checking, items[i].Name, 0);
                if (!HashFile(items[i], CopyStep.Checking).SequenceEqual(written[i])) wrong.Add(items[i].Name);
            }
            Report(CopyStep.Checking, "", 0);
            if (wrong.Count > 0)
                throw new PrepareException(Outcome.CopyFailed, wrong.Count + " file(s) did not read back as written, for "
                                           + "example " + string.Join(", ", wrong.Take(3))
                                           + ". Start the copy again; if it happens again, the drive is faulty.");
        }

        private static void MakeFolder(string folder)
        {
            try
            {
                Directory.CreateDirectory(folder);
            }
            catch (Exception e)
            {
                if (!(e is IOException || e is UnauthorizedAccessException)) throw;
                throw WriteFailed(folder, e);
            }
        }

        // Returns the hash of the bytes read from the source.
        private byte[] CopyOne(CopyItem item)
        {
            string part = item.Destination + PartSuffix;
            bool whole = false;
            Report(CopyStep.Copying, item.Name, 0);
            try
            {
                byte[] hash;
                using (SHA1 sha = SHA1.Create())
                using (Stream source = OpenSource(item))
                using (FileStream target = new FileStream(part, FileMode.Create, FileAccess.Write, FileShare.None,
                                                          buffer.Length, FileOptions.SequentialScan))
                {
                    long length = 0;
                    int read;
                    while ((read = ReadSource(item, source)) > 0)
                    {
                        target.Write(buffer, 0, read);
                        sha.TransformBlock(buffer, 0, read, null, 0);
                        length += read;
                        Report(CopyStep.Copying, item.Name, read);
                    }
                    if (length != item.Size) throw GameSources.Bad(item.Name + " changed or is cut off in your copy.");
                    sha.TransformFinalBlock(buffer, 0, 0);
                    hash = sha.Hash;
                }
                Replace(part, item.Destination);
                whole = true;
                return hash;
            }
            catch (Exception e)
            {
                if (!(e is IOException || e is UnauthorizedAccessException)) throw;
                throw WriteFailed(item.Name, e);
            }
            finally
            {
                if (!whole && File.Exists(part)) TryDelete(part);
            }
        }

        private static PrepareException WriteFailed(string name, Exception e)
        {
            const int HandleDiskFull = 39, DiskFull = 112;
            int code = e.HResult & 0xFFFF;
            if (e is IOException && (code == DiskFull || code == HandleDiskFull))
                return new PrepareException(Outcome.NoSpace, "The drive is full. Free some space and start the copy again.");
            return new PrepareException(Outcome.CopyFailed, "Could not write " + name + ": " + e.Message.TrimEnd('.')
                                        + ". Check that the drive is still connected, then start the copy again.");
        }

        private Stream OpenSource(CopyItem item)
        {
            try
            {
                return item.Open();
            }
            catch (Exception e)
            {
                if (!(e is IOException || e is UnauthorizedAccessException)) throw;
                throw ReadFailed(item, e);
            }
        }

        private int ReadSource(CopyItem item, Stream source)
        {
            cancel.ThrowIfCancellationRequested();
            try
            {
                return source.Read(buffer, 0, buffer.Length);
            }
            catch (IOException e)
            {
                throw ReadFailed(item, e);
            }
        }

        private static PrepareException ReadFailed(CopyItem item, Exception e)
        {
            return GameSources.Bad("Could not read " + item.Name + " from your copy of the game: " + e.Message);
        }

        private byte[] HashSource(CopyItem item)
        {
            using (SHA1 sha = SHA1.Create())
            using (Stream source = OpenSource(item))
            {
                int read;
                while ((read = ReadSource(item, source)) > 0)
                {
                    sha.TransformBlock(buffer, 0, read, null, 0);
                    Report(CopyStep.Comparing, item.Name, read);
                }
                sha.TransformFinalBlock(buffer, 0, 0);
                return sha.Hash;
            }
        }

        // The hash of the destination as the drive holds it. With a step, the bytes count towards the progress.
        private byte[] HashFile(CopyItem item, CopyStep? step = null)
        {
            try
            {
                using (SHA1 sha = SHA1.Create())
                using (Stream file = UncachedFile.Open(item.Destination))
                {
                    int read;
                    while ((read = file.Read(buffer, 0, buffer.Length)) > 0)
                    {
                        cancel.ThrowIfCancellationRequested();
                        sha.TransformBlock(buffer, 0, read, null, 0);
                        if (step != null) Report(step.Value, item.Name, read);
                    }
                    sha.TransformFinalBlock(buffer, 0, 0);
                    return sha.Hash;
                }
            }
            catch (Exception e)
            {
                if (!(e is IOException || e is UnauthorizedAccessException)) throw;
                throw new PrepareException(Outcome.CopyFailed, "Could not read back " + item.Name + ": " + e.Message);
            }
        }

        // Copied and checked bytes move the whole job on; compared ones only when a file turns out to be the same
        // (FindDifferent), as a file that differs still has both steps ahead.
        private void Report(CopyStep step, string file, int bytes)
        {
            stepDone += bytes;
            if (step != CopyStep.Comparing) done += bytes;
            if (progress == null) return;
            reported = Math.Max(reported, total == 0 ? 1 : Math.Min(1, (double)done / total));
            progress(new CopyProgress
            {
                Step = step, File = file, StepDone = stepDone, StepTotal = stepTotal, Overall = reported,
            });
        }

        [DllImport("kernel32.dll", CharSet = CharSet.Unicode, SetLastError = true)]
        private static extern bool MoveFileEx(string from, string to, int flags);

        // Puts the finished file in its place in one step, over an older file of that name.
        private static void Replace(string part, string destination)
        {
            const int ReplaceExisting = 1;
            if (!MoveFileEx(part, destination, ReplaceExisting)) throw new IOException(new Win32Exception().Message);
        }

        private static void TryDelete(string path)
        {
            try
            {
                File.Delete(path);
            }
            catch (Exception e)
            {
                if (!(e is IOException || e is UnauthorizedAccessException)) throw;
            }
        }
    }
}
