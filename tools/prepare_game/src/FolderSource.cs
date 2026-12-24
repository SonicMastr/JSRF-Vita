// The game as a folder that another program extracted from a disc.
using System;
using System.Collections.Generic;
using System.IO;
using System.Threading;

namespace PrepareGame
{
    public sealed class FolderSource : IGameSource
    {
        private readonly string root;
        private readonly List<SourceFile> files = new List<SourceFile>();
        private readonly List<string> folders = new List<string>();

        private FolderSource(string root)
        {
            this.root = root;
        }

        public IList<SourceFile> Files { get { return files; } }
        public IList<string> Folders { get { return folders; } }

        public static FolderSource Open(string path, CancellationToken cancel)
        {
            FolderSource source = new FolderSource(Path.GetFullPath(path));
            source.Read(new DirectoryInfo(source.root), "", 0, cancel);
            return source;
        }

        private void Read(DirectoryInfo folder, string prefix, int depth, CancellationToken cancel)
        {
            // A link that leads back up would otherwise go on for ever.
            if (depth > GameSources.MaxDepth || files.Count + folders.Count > GameSources.MaxEntries)
                throw GameSources.Bad("The folder has too many levels or files to be an extracted game disc.");
            cancel.ThrowIfCancellationRequested();
            foreach (FileInfo file in folder.GetFiles())
                files.Add(new SourceFile(prefix + file.Name, file.Length, 0));
            foreach (DirectoryInfo child in folder.GetDirectories())
            {
                folders.Add(prefix + child.Name);
                Read(child, prefix + child.Name + "\\", depth + 1, cancel);
            }
        }

        public Stream OpenRead(SourceFile file)
        {
            return new FileStream(Path.Combine(root, file.Path), FileMode.Open, FileAccess.Read, FileShare.Read, 1 << 16,
                                  FileOptions.SequentialScan);
        }

        public void Dispose()
        {
        }
    }
}
