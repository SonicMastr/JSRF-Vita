// Starts the window, or with options the command line.
using System;
using System.IO;
using System.Runtime.InteropServices;
using System.Threading;
using System.Windows.Forms;

namespace PrepareGame
{
    internal static class Program
    {
        [STAThread]
        private static int Main(string[] args)
        {
            // One path that exists is a file or folder dropped on the program's icon.
            if (args.Length == 0 || (args.Length == 1 && (File.Exists(args[0]) || Directory.Exists(args[0]))))
            {
                Application.EnableVisualStyles();
                Application.SetCompatibleTextRenderingDefault(false);
                Application.Run(new MainForm(args.Length == 1 ? args[0] : null));
                return 0;
            }

            ConnectConsole();
            using (CancellationTokenSource cancel = new CancellationTokenSource())
            {
                Console.CancelKeyPress += (sender, e) =>
                {
                    e.Cancel = true;
                    cancel.Cancel();
                };
                return CommandLine.Run(args, Console.Out, cancel.Token);
            }
        }

        [DllImport("kernel32.dll")]
        private static extern IntPtr GetStdHandle(int which);

        [DllImport("kernel32.dll")]
        private static extern bool AttachConsole(int process);

        // A window program has no console. Output that is redirected to a file or a pipe already works; otherwise it
        // goes to the console the program was started from.
        private static void ConnectConsole()
        {
            const int StandardOutput = -11, ParentProcess = -1;
            IntPtr output = GetStdHandle(StandardOutput);
            if (output == IntPtr.Zero || output == new IntPtr(-1)) AttachConsole(ParentProcess);
        }
    }
}
