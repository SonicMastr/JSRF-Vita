// A minimal test runner: the compiler that is part of Windows comes without a test framework. Every static method
// marked [Test] is a test; a test fails by throwing. TestMain runs them all and exits with 1 when one failed.
using System;
using System.Collections.Generic;
using System.IO;
using System.Reflection;

namespace PrepareGame.Tests
{
    [AttributeUsage(AttributeTargets.Method)]
    public sealed class TestAttribute : Attribute
    {
    }

    public sealed class TestFailed : Exception
    {
        public TestFailed(string message) : base(message)
        {
        }
    }

    public static class Check
    {
        public static void True(bool value, string what)
        {
            if (!value) throw new TestFailed("expected: " + what);
        }

        public static void Equal<T>(T expected, T actual, string what)
        {
            if (!EqualityComparer<T>.Default.Equals(expected, actual))
                throw new TestFailed(what + ": expected <" + expected + ">, got <" + actual + ">");
        }

        public static void Contains(string part, string text, string what)
        {
            if (text == null || text.IndexOf(part, StringComparison.OrdinalIgnoreCase) < 0)
                throw new TestFailed(what + ": <" + text + "> does not contain <" + part + ">");
        }

        public static void Bytes(byte[] expected, byte[] actual, string what)
        {
            Equal(expected.Length, actual.Length, what + " (length)");
            for (int i = 0; i < expected.Length; i++)
                if (expected[i] != actual[i]) throw new TestFailed(what + ": byte " + i + " differs");
        }

        // The action must stop with a PrepareException of this outcome; its message is returned for more checks.
        public static string Fails(Outcome outcome, Action action)
        {
            try
            {
                action();
            }
            catch (PrepareException e)
            {
                Equal(outcome, e.Outcome, "outcome of <" + e.Message + ">");
                return e.Message;
            }
            throw new TestFailed("expected a failure of kind " + outcome + ", but nothing was thrown");
        }
    }

    public static class TestMain
    {
        private static string work;
        private static int folders;

        // A new empty folder for one test.
        public static string NewFolder()
        {
            string folder = Path.Combine(work, "t" + (++folders));
            Directory.CreateDirectory(folder);
            return folder;
        }

        public static int Main(string[] args)
        {
            work = Path.GetFullPath(args.Length > 0 ? args[0] : "prepare-game-tests");
            string only = args.Length > 1 ? args[1] : "";
            if (Directory.Exists(work)) Directory.Delete(work, true);
            Directory.CreateDirectory(work);

            int passed = 0, failed = 0;
            foreach (Type type in Assembly.GetExecutingAssembly().GetTypes())
            {
                foreach (MethodInfo method in type.GetMethods(BindingFlags.Public | BindingFlags.Static))
                {
                    if (method.GetCustomAttributes(typeof(TestAttribute), false).Length == 0) continue;
                    string name = type.Name + "." + method.Name;
                    if (name.IndexOf(only, StringComparison.OrdinalIgnoreCase) < 0) continue;
                    try
                    {
                        method.Invoke(null, null);
                        passed++;
                    }
                    catch (TargetInvocationException e)
                    {
                        failed++;
                        Exception inner = e.InnerException;
                        Console.WriteLine("FAIL " + name + ": " + (inner is TestFailed ? inner.Message : inner.ToString()));
                    }
                }
            }
            if (failed == 0) Directory.Delete(work, true);
            Console.WriteLine(passed + " passed, " + failed + " failed");
            return failed == 0 ? 0 : 1;
        }
    }
}
