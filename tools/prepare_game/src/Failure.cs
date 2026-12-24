using System;

namespace PrepareGame
{
    // How a job ended. The values are the command line's exit codes (README.md).
    public enum Outcome
    {
        Ready = 0,
        UnexpectedError = 1,
        BadCommandLine = 2,
        BadSource = 3,
        WrongGame = 4,
        NoSpace = 5,
        CopyFailed = 6,
        Cancelled = 7,
        NotComplete = 8,
    }

    // A failure the user can act on; the message is shown to them as it is.
    public sealed class PrepareException : Exception
    {
        public PrepareException(Outcome outcome, string message) : base(message)
        {
            Outcome = outcome;
        }

        public Outcome Outcome { get; private set; }
    }
}
