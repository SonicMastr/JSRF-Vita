// Where the game's files come from: a disc image (DiscImage) or a folder extracted from one (FolderSource).
using System;
using System.Collections.Generic;
using System.IO;
using System.Threading;

namespace PrepareGame
{
    // One file of the game, by its path within the game, with '\' between the names.
    public sealed class SourceFile
    {
        public SourceFile(string path, long size, long position)
        {
            Path = path;
            Size = size;
            Position = position;
        }

        public string Path { get; private set; }
        public long Size { get; private set; }
        public long Position { get; private set; }  // where it starts in a disc image; 0 in a folder
    }

    public interface IGameSource : IDisposable
    {
        IList<SourceFile> Files { get; }
        IList<string> Folders { get; }  // every folder, the empty ones too, a parent before its children
        Stream OpenRead(SourceFile file);
    }

    public static class GameSources
    {
        // Limits no real disc comes near; past them a tree is taken to be damaged (or a folder to loop).
        public const int MaxDepth = 32;
        public const int MaxEntries = 100000;

        // A folder, the default.xbe in one, or an image file.
        public static IGameSource Open(string path, CancellationToken cancel)
        {
            try
            {
                if (Directory.Exists(path)) return FolderSource.Open(path, cancel);
                if (!File.Exists(path)) throw Bad("There is no file or folder at " + path + ".");
                if (string.Equals(Path.GetFileName(path), "default.xbe", StringComparison.OrdinalIgnoreCase))
                    return FolderSource.Open(Path.GetDirectoryName(Path.GetFullPath(path)), cancel);
                return DiscImage.Open(path, cancel);
            }
            catch (OperationCanceledException)
            {
                throw new PrepareException(Outcome.Cancelled, "Cancelled.");
            }
            catch (IOException e)
            {
                throw Bad("Could not read your copy of the game: " + e.Message);
            }
            catch (UnauthorizedAccessException e)
            {
                throw Bad("Could not read your copy of the game: " + e.Message);
            }
        }

        public static PrepareException Bad(string message)
        {
            return new PrepareException(Outcome.BadSource, message);
        }
    }
}
