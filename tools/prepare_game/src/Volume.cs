// How much room a target has. An interface, so that the tests can have a full disk.
using System;
using System.ComponentModel;
using System.IO;
using System.Runtime.InteropServices;

namespace PrepareGame
{
    public interface IVolume
    {
        long FreeBytes(string folder);
        long ClusterSize(string folder);  // the unit files take room in
    }

    public sealed class DiskVolume : IVolume
    {
        [DllImport("kernel32.dll", CharSet = CharSet.Unicode, SetLastError = true)]
        private static extern bool GetDiskFreeSpaceEx(string folder, out long free, out long total, out long totalFree);

        [DllImport("kernel32.dll", CharSet = CharSet.Unicode, SetLastError = true)]
        private static extern bool GetDiskFreeSpace(string root, out uint sectorsPerCluster, out uint bytesPerSector,
                                                    out uint freeClusters, out uint clusters);

        public long FreeBytes(string folder)
        {
            // The folder need not exist yet; the closest one above that does is on the same drive.
            while (folder != null && !Directory.Exists(folder)) folder = Path.GetDirectoryName(folder);
            long free, total, totalFree;
            if (folder == null || !GetDiskFreeSpaceEx(folder, out free, out total, out totalFree))
                throw new IOException("The drive is not there: " + new Win32Exception().Message);
            return free;
        }

        public long ClusterSize(string folder)
        {
            uint sectors, bytes, freeClusters, clusters;
            string root = Path.GetPathRoot(folder);
            if (!root.EndsWith("\\")) root += "\\";
            if (GetDiskFreeSpace(root, out sectors, out bytes, out freeClusters, out clusters) && sectors * bytes > 0)
                return (long)sectors * bytes;
            return 32768;
        }
    }
}
