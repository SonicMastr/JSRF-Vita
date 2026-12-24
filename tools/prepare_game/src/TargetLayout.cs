// Where the files go: the port reads ux0:data/jsrf/game/default.xbe, ux0:data/jsrf/game/Media/... and its shader bank
// ux0:data/jsrf/bank.jet2gxm (jet2/port/platform/src/paths.cpp, jet2/port/host/renderer.cpp). The same layout is made
// below a drive (a Vita's memory card over USB is ux0:) or below a folder that is copied to ux0: later.
using System;
using System.IO;

namespace PrepareGame
{
    public sealed class TargetLayout
    {
        private TargetLayout(string root)
        {
            Root = root;
        }

        public string Root { get; private set; }  // ...\data\jsrf
        public string GameFolder { get { return Path.Combine(Root, "game"); } }
        public string BankFile { get { return Path.Combine(Root, "bank.jet2gxm"); } }

        // chosen is a drive or a folder. A folder that already is data, or data\jsrf, is used as that.
        public static TargetLayout For(string chosen)
        {
            string full;
            try
            {
                string text = chosen.Trim();
                if (text.Length == 2 && text[1] == ':') text += "\\";  // "E:" alone means the current folder of E:
                full = Path.GetFullPath(text).TrimEnd('\\');
            }
            catch (Exception e)
            {
                if (!(e is ArgumentException || e is NotSupportedException || e is IOException)) throw;
                throw new PrepareException(Outcome.CopyFailed, "\"" + chosen + "\" is not a folder that can be written to.");
            }
            if (full.EndsWith(":")) full += "\\";

            string leaf = Path.GetFileName(full);
            string parent = Path.GetDirectoryName(full);
            if (Same(leaf, "jsrf") && parent != null && Same(Path.GetFileName(parent), "data")) return new TargetLayout(full);
            if (Same(leaf, "data")) return new TargetLayout(Path.Combine(full, "jsrf"));
            return new TargetLayout(Path.Combine(full, "data\\jsrf"));
        }

        // The place of a file of the game. The two names the port asks for are written as it asks for them.
        public string PlaceOf(string gamePath)
        {
            int slash = gamePath.IndexOf('\\');
            string first = slash < 0 ? gamePath : gamePath.Substring(0, slash);
            string rest = slash < 0 ? "" : gamePath.Substring(slash);
            if (Same(first, "default.xbe")) first = "default.xbe";
            if (Same(first, "Media")) first = "Media";
            return Path.Combine(GameFolder, first + rest);
        }

        private static bool Same(string a, string b)
        {
            return string.Equals(a, b, StringComparison.OrdinalIgnoreCase);
        }

        // True when path is folder or lies below it.
        public static bool IsWithin(string path, string folder)
        {
            string inner = Path.GetFullPath(path).TrimEnd('\\') + "\\";
            string outer = Path.GetFullPath(folder).TrimEnd('\\') + "\\";
            return inner.StartsWith(outer, StringComparison.OrdinalIgnoreCase);
        }
    }
}
