// Which names from a disc may be used as file names. A damaged or hostile image must not write outside the output
// folder, and Windows silently changes or refuses some names (trailing dots and spaces, device names).
using System;
using System.Linq;

namespace PrepareGame
{
    public static class FileNames
    {
        private static readonly string[] Devices = { "CON", "PRN", "AUX", "NUL" };

        public static bool IsSafe(string name)
        {
            if (string.IsNullOrEmpty(name) || name == "." || name == "..") return false;
            if (name.Any(c => c < ' ' || "\\/:*?\"<>|".IndexOf(c) >= 0)) return false;
            if (name.EndsWith(".") || name.EndsWith(" ")) return false;
            string stem = name.Split('.')[0].TrimEnd().ToUpperInvariant();
            if (Devices.Contains(stem)) return false;
            bool port = stem.Length == 4 && (stem.StartsWith("COM") || stem.StartsWith("LPT")) && char.IsDigit(stem[3]);
            return !port;
        }

        // The name with control characters made visible, for a message.
        public static string Printable(string name)
        {
            return string.Concat(name.Select(c => c < ' ' ? "\\x" + ((int)c).ToString("X2") : c.ToString()));
        }
    }
}
