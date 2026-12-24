// The window: choose your copy of the game, choose where the files go, press Copy. The work itself is Job's; this file
// only shows it. Copying and checking run on a worker thread; a timer draws the progress it last reported.
using System;
using System.Diagnostics;
using System.Drawing;
using System.IO;
using System.Linq;
using System.Threading;
using System.Windows.Forms;

namespace PrepareGame
{
    internal sealed class MainForm : Form
    {
        private static readonly Color Good = Color.FromArgb(0, 110, 40);
        private static readonly Color Bad = Color.FromArgb(170, 0, 0);
        private static readonly Color Caution = Color.FromArgb(150, 90, 0);

        private readonly TextBox sourceText = new TextBox();
        private readonly Button imageButton = new Button();
        private readonly Button folderButton = new Button();
        private readonly Label sourceStatus = new Label();
        private readonly RadioButton driveChoice = new RadioButton();
        private readonly RadioButton folderChoice = new RadioButton();
        private readonly ComboBox drives = new ComboBox();
        private readonly Button refreshButton = new Button();
        private readonly TextBox targetText = new TextBox();
        private readonly Button browseTargetButton = new Button();
        private readonly Label targetPreview = new Label();
        private readonly TextBox bankText = new TextBox();
        private readonly Button browseBankButton = new Button();
        private readonly ProgressBar progressBar = new ProgressBar();
        private readonly Label status = new Label();
        private readonly Label note = new Label();
        private readonly Button openButton = new Button();
        private readonly Button copyButton = new Button();
        private readonly Button cancelButton = new Button();

        private readonly System.Windows.Forms.Timer progressTimer = new System.Windows.Forms.Timer();
        private readonly System.Windows.Forms.Timer sourceTimer = new System.Windows.Forms.Timer();
        private CancellationTokenSource sourceCheck;
        private CancellationTokenSource running;
        private volatile CopyProgress latest;
        private GameInfo game;          // of the source in the field, once it has been looked at
        private string finishedFolder;  // where the last good copy went
        private bool closeWhenStopped;

        public MainForm(string source)
        {
            Text = "Prepare Jet Set Radio Future for PS Vita";
            Font = SystemFonts.MessageBoxFont;
            AutoScaleDimensions = new SizeF(96, 96);
            AutoScaleMode = AutoScaleMode.Dpi;
            ClientSize = new Size(640, 500);
            MinimumSize = new Size(560, 520);
            StartPosition = FormStartPosition.CenterScreen;

            BuildLayout();
            Connect();
            RefreshDrives();
            string bankBeside = Path.Combine(Application.StartupPath, "bank.jet2gxm");
            if (File.Exists(bankBeside)) bankText.Text = bankBeside;
            if (source != null) SetSource(source);
            else ShowSourceStatus("Choose the disc image (.iso) or folder of your own game, or drop it on this window.",
                                  SystemColors.GrayText);
            UpdateButtons();
        }

        // ---- Layout ----

        private void BuildLayout()
        {
            TableLayoutPanel page = new TableLayoutPanel
            {
                Dock = DockStyle.Fill,
                ColumnCount = 1,
                Padding = new Padding(12),
            };
            page.ColumnStyles.Add(new ColumnStyle(SizeType.Percent, 100));

            AddHeading(page, "1. Your copy of the game");
            sourceText.Anchor = AnchorStyles.Left | AnchorStyles.Right;
            SetButton(imageButton, "&Image file...");
            SetButton(folderButton, "&Folder...");
            AddRow(page, sourceText, imageButton, folderButton);
            SetNote(sourceStatus);
            page.Controls.Add(sourceStatus);

            AddHeading(page, "2. Where the files go");
            driveChoice.Text = "&Vita memory card (USB):";
            driveChoice.AutoSize = true;
            driveChoice.Anchor = AnchorStyles.Left;
            drives.DropDownStyle = ComboBoxStyle.DropDownList;
            drives.Anchor = AnchorStyles.Left | AnchorStyles.Right;
            SetButton(refreshButton, "&Refresh");
            folderChoice.Text = "Folder on this &PC:";
            folderChoice.AutoSize = true;
            folderChoice.Anchor = AnchorStyles.Left;
            targetText.Anchor = AnchorStyles.Left | AnchorStyles.Right;
            SetButton(browseTargetButton, "&Browse...");
            // Both radio buttons must share one parent, or each could be on at the same time.
            TableLayoutPanel targets = new TableLayoutPanel
            {
                ColumnCount = 3, RowCount = 2, AutoSize = true, Anchor = AnchorStyles.Left | AnchorStyles.Right,
                Margin = Padding.Empty,
            };
            targets.ColumnStyles.Add(new ColumnStyle(SizeType.AutoSize));
            targets.ColumnStyles.Add(new ColumnStyle(SizeType.Percent, 100));
            targets.ColumnStyles.Add(new ColumnStyle(SizeType.AutoSize));
            targets.Controls.Add(driveChoice, 0, 0);
            targets.Controls.Add(drives, 1, 0);
            targets.Controls.Add(refreshButton, 2, 0);
            targets.Controls.Add(folderChoice, 0, 1);
            targets.Controls.Add(targetText, 1, 1);
            targets.Controls.Add(browseTargetButton, 2, 1);
            page.Controls.Add(targets);
            SetNote(targetPreview);
            page.Controls.Add(targetPreview);

            AddHeading(page, "3. Shader bank (bank.jet2gxm), if you have one");
            bankText.Anchor = AnchorStyles.Left | AnchorStyles.Right;
            SetButton(browseBankButton, "Bro&wse...");
            AddRow(page, bankText, browseBankButton);

            progressBar.Maximum = 1000;
            progressBar.Anchor = AnchorStyles.Left | AnchorStyles.Right;
            progressBar.Margin = new Padding(3, 8, 3, 3);
            page.Controls.Add(progressBar);
            SetNote(status);
            page.Controls.Add(status);

            // What is still missing after a copy. Its row takes the room that is left, which keeps the buttons at the
            // bottom of the window.
            note.Dock = DockStyle.Fill;
            note.UseMnemonic = false;
            note.ForeColor = Caution;
            page.Controls.Add(note);

            FlowLayoutPanel buttons = new FlowLayoutPanel
            {
                FlowDirection = FlowDirection.RightToLeft, AutoSize = true, Anchor = AnchorStyles.Left | AnchorStyles.Right,
                WrapContents = false, Margin = Padding.Empty,
            };
            SetButton(cancelButton, "Cancel");
            SetButton(copyButton, "&Copy files");
            SetButton(openButton, "&Open folder");
            buttons.Controls.Add(cancelButton);
            buttons.Controls.Add(copyButton);
            buttons.Controls.Add(openButton);
            page.Controls.Add(buttons);

            Label own = new Label();
            SetNote(own);
            own.Text = "You need your own copy of the game. This program holds and downloads no game data.";
            own.Margin = new Padding(3, 4, 3, 0);
            page.Controls.Add(own);

            // Every row is as high as its content, except the note's, which gets the rest.
            foreach (Control control in page.Controls)
                page.RowStyles.Add(control == note ? new RowStyle(SizeType.Percent, 100) : new RowStyle(SizeType.AutoSize));
            Controls.Add(page);

            // Buttons in a right-to-left panel would otherwise be tabbed through backwards.
            openButton.TabIndex = 0;
            copyButton.TabIndex = 1;
            cancelButton.TabIndex = 2;
            AcceptButton = copyButton;
            CancelButton = cancelButton;
        }

        private void AddHeading(TableLayoutPanel page, string text)
        {
            page.Controls.Add(new Label
            {
                Text = text, AutoSize = true, Font = new Font(Font, FontStyle.Bold), Margin = new Padding(3, 6, 3, 3),
            });
        }

        // A field that takes the width, and its buttons.
        private static void AddRow(TableLayoutPanel page, Control field, params Control[] buttons)
        {
            TableLayoutPanel row = new TableLayoutPanel
            {
                ColumnCount = 1 + buttons.Length, RowCount = 1, AutoSize = true,
                Anchor = AnchorStyles.Left | AnchorStyles.Right, Margin = Padding.Empty,
            };
            row.ColumnStyles.Add(new ColumnStyle(SizeType.Percent, 100));
            row.Controls.Add(field, 0, 0);
            for (int i = 0; i < buttons.Length; i++)
            {
                row.ColumnStyles.Add(new ColumnStyle(SizeType.AutoSize));
                row.Controls.Add(buttons[i], i + 1, 0);
            }
            page.Controls.Add(row);
        }

        private static void SetButton(Button button, string text)
        {
            button.Text = text;
            button.AutoSize = true;
            button.MinimumSize = new Size(88, 26);
            button.Anchor = AnchorStyles.Left | AnchorStyles.Right;
        }

        // A line of explanation that wraps to the width of the window.
        private static void SetNote(Label label)
        {
            label.AutoSize = true;
            label.UseMnemonic = false;
            label.Anchor = AnchorStyles.Left | AnchorStyles.Right;
            label.ForeColor = SystemColors.GrayText;
        }

        // ---- Behaviour ----

        private void Connect()
        {
            imageButton.Click += (s, e) => ChooseImage();
            folderButton.Click += (s, e) => ChooseFolder("Choose the folder with default.xbe and Media", SetSource);
            browseTargetButton.Click += (s, e) => ChooseFolder("Choose where the files go", SetTargetFolder);
            browseBankButton.Click += (s, e) => ChooseBank();
            refreshButton.Click += (s, e) => RefreshDrives();
            // A choice the user makes puts the last copy's outcome away. (A drive that comes or goes does not.)
            driveChoice.Click += (s, e) => ForgetResult();
            folderChoice.Click += (s, e) => ForgetResult();
            drives.SelectionChangeCommitted += (s, e) => ForgetResult();
            bankText.TextChanged += (s, e) => ForgetResult();
            driveChoice.CheckedChanged += (s, e) => UpdateButtons();
            folderChoice.CheckedChanged += (s, e) => UpdateButtons();
            drives.SelectedIndexChanged += (s, e) => UpdateButtons();
            // Choosing from the list or typing a folder also chooses that kind of target.
            drives.DropDown += (s, e) => driveChoice.Checked = true;
            targetText.TextChanged += (s, e) =>
            {
                if (targetText.Text.Length > 0) folderChoice.Checked = true;
                ForgetResult();
            };
            sourceText.TextChanged += (s, e) =>
            {
                // Looked at once the typing stops.
                game = null;
                ShowSourceStatus("", SystemColors.GrayText);
                sourceTimer.Stop();
                sourceTimer.Start();
                ForgetResult();
            };
            sourceTimer.Interval = 600;
            sourceTimer.Tick += (s, e) => LookAtSource();
            progressTimer.Interval = 100;
            progressTimer.Tick += (s, e) => ShowProgress();
            copyButton.Click += (s, e) => StartCopy();
            cancelButton.Click += (s, e) => StopCopy();
            openButton.Click += (s, e) => Process.Start("explorer.exe", "\"" + finishedFolder + "\"");
            AcceptDrops(this);
        }

        private void ForgetResult()
        {
            if (running == null)
            {
                finishedFolder = null;
                progressBar.Value = 0;
                ShowStatus("", SystemColors.ControlText);
            }
            UpdateButtons();
        }

        private void AcceptDrops(Control control)
        {
            control.AllowDrop = true;
            control.DragEnter += (s, e) =>
                e.Effect = running == null && e.Data.GetDataPresent(DataFormats.FileDrop) ? DragDropEffects.Copy
                                                                                          : DragDropEffects.None;
            control.DragDrop += (s, e) => Dropped((string[])e.Data.GetData(DataFormats.FileDrop));
            foreach (Control child in control.Controls) AcceptDrops(child);
        }

        private void Dropped(string[] paths)
        {
            if (running != null || paths == null || paths.Length == 0) return;
            string path = paths[0];
            if (path.EndsWith(".jet2gxm", StringComparison.OrdinalIgnoreCase)) bankText.Text = path;
            else SetSource(path);
        }

        internal void SetSource(string path)
        {
            sourceText.Text = path;
            sourceTimer.Stop();
            LookAtSource();
        }

        internal void SetTargetFolder(string path)
        {
            targetText.Text = path;
            folderChoice.Checked = true;
        }

        internal void SetBank(string path)
        {
            bankText.Text = path;
        }

        // Reads the source's file list and checks that it is the game, on a worker thread.
        private void LookAtSource()
        {
            sourceTimer.Stop();
            if (sourceCheck != null) sourceCheck.Cancel();
            game = null;
            string path = sourceText.Text.Trim().Trim('"');
            UpdateButtons();
            if (path.Length == 0) return;

            CancellationTokenSource check = sourceCheck = new CancellationTokenSource();
            ShowSourceStatus("Looking at your copy...", SystemColors.GrayText);
            ThreadPool.QueueUserWorkItem(state =>
            {
                GameInfo found = null;
                string problem = null;
                try
                {
                    using (IGameSource source = GameSources.Open(path, check.Token)) found = GameCheck.Inspect(source);
                }
                catch (Exception e)
                {
                    problem = e.Message;
                }
                OnWindowThread(() =>
                {
                    if (check != sourceCheck) return;  // the field has changed since
                    game = found;
                    if (found == null) ShowSourceStatus(problem, Bad);
                    else if (found.Warnings.Count > 0) ShowSourceStatus(string.Join(" ", found.Warnings), Caution);
                    else
                        ShowSourceStatus("Found " + found.Title + ": " + found.FileCount.ToString("N0") + " files, "
                                         + Sizes.Text(found.TotalBytes) + ".", Good);
                    UpdateButtons();
                });
            });
        }

        private void OnWindowThread(Action action)
        {
            try
            {
                if (IsHandleCreated) BeginInvoke(action);
            }
            catch (InvalidOperationException)
            {
                // The window has been closed meanwhile.
            }
        }

        protected override void OnShown(EventArgs e)
        {
            base.OnShown(e);
            // A source given at the start may have been looked at before there was a window to tell.
            if (sourceText.Text.Length > 0 && game == null) LookAtSource();
        }

        private void ShowSourceStatus(string text, Color color)
        {
            sourceStatus.Text = text;
            sourceStatus.ForeColor = color;
        }

        private void ChooseImage()
        {
            using (OpenFileDialog dialog = new OpenFileDialog())
            {
                dialog.Title = "Choose the image of your game disc";
                dialog.Filter = "Disc images (*.iso;*.xiso)|*.iso;*.xiso|default.xbe|default.xbe|All files (*.*)|*.*";
                if (dialog.ShowDialog(this) == DialogResult.OK) SetSource(dialog.FileName);
            }
        }

        private void ChooseFolder(string title, Action<string> chosen)
        {
            using (FolderBrowserDialog dialog = new FolderBrowserDialog())
            {
                dialog.Description = title;
                if (dialog.ShowDialog(this) == DialogResult.OK) chosen(dialog.SelectedPath);
            }
        }

        private void ChooseBank()
        {
            using (OpenFileDialog dialog = new OpenFileDialog())
            {
                dialog.Title = "Choose the shader bank";
                dialog.Filter = "Shader bank (*.jet2gxm)|*.jet2gxm|All files (*.*)|*.*";
                if (dialog.ShowDialog(this) == DialogResult.OK) bankText.Text = dialog.FileName;
            }
        }

        private sealed class Drive
        {
            public string Root;
            public string Text;

            public override string ToString()
            {
                return Text;
            }
        }

        private void RefreshDrives()
        {
            Drive selected = drives.SelectedItem as Drive;
            drives.Items.Clear();
            foreach (DriveInfo info in DriveInfo.GetDrives().Where(d => d.DriveType == DriveType.Removable))
            {
                try
                {
                    if (!info.IsReady) continue;
                    string label = info.VolumeLabel.Length == 0 ? "Removable drive" : info.VolumeLabel;
                    drives.Items.Add(new Drive
                    {
                        Root = info.Name,
                        Text = info.Name.TrimEnd('\\') + "  " + label + " (" + Sizes.Text(info.AvailableFreeSpace) + " free)",
                    });
                }
                catch (IOException)
                {
                    // Removed while being asked.
                }
            }

            bool any = drives.Items.Count > 0;
            if (any)
            {
                int index = 0;
                for (int i = 0; i < drives.Items.Count; i++)
                    if (selected != null && ((Drive)drives.Items[i]).Root == selected.Root) index = i;
                drives.SelectedIndex = index;
            }
            else
            {
                drives.Items.Add("No USB drive found");
                drives.SelectedIndex = 0;
            }
            driveChoice.Enabled = drives.Enabled = any && running == null;
            // A drive that appears is offered, unless a folder has been typed.
            if (any && targetText.Text.Length == 0) driveChoice.Checked = true;
            if (!any) folderChoice.Checked = true;
            UpdateButtons();
        }

        protected override void WndProc(ref Message message)
        {
            base.WndProc(ref message);
            const int DeviceChange = 0x0219, Arrived = 0x8000, Removed = 0x8004;
            if (message.Msg != DeviceChange || running != null) return;
            // Other messages' WParam need not fit an int, so it is read only here.
            long what = message.WParam.ToInt64();
            if (what == Arrived || what == Removed) RefreshDrives();
        }

        private string ChosenTarget()
        {
            if (driveChoice.Checked)
            {
                Drive drive = drives.SelectedItem as Drive;
                return drive == null ? null : drive.Root;
            }
            string folder = targetText.Text.Trim().Trim('"');
            return folder.Length == 0 ? null : folder;
        }

        private void UpdateButtons()
        {
            string target = ChosenTarget();
            string preview = "";
            if (target != null)
            {
                try
                {
                    preview = "The files are written to " + TargetLayout.For(target).Root
                              + (driveChoice.Checked ? "" : "; copy its data folder to ux0: on the Vita later.");
                }
                catch (PrepareException e)
                {
                    preview = e.Message;
                }
            }
            else
            {
                preview = "Connect the Vita by USB (in VitaShell), or choose a folder.";
            }
            targetPreview.Text = preview;
            copyButton.Enabled = running == null && game != null && target != null;
            cancelButton.Enabled = running != null && !running.IsCancellationRequested;
            openButton.Visible = running == null && finishedFolder != null;
        }

        private void SetInputsEnabled(bool enabled)
        {
            foreach (Control control in new Control[]
                     {
                         sourceText, imageButton, folderButton, driveChoice, folderChoice, drives, refreshButton,
                         targetText, browseTargetButton, bankText, browseBankButton,
                     })
                control.Enabled = enabled;
        }

        internal void StartCopy()
        {
            string target = ChosenTarget();
            if (running != null || game == null || target == null) return;
            if (game.Warnings.Count > 0
                && MessageBox.Show(this, string.Join("\n", game.Warnings) + "\n\nCopy it anyway?", Text,
                                   MessageBoxButtons.YesNo, MessageBoxIcon.Warning,
                                   MessageBoxDefaultButton.Button2) != DialogResult.Yes)
                return;

            string bank = bankText.Text.Trim().Trim('"');
            Job job = new Job
            {
                From = sourceText.Text.Trim().Trim('"'), To = target, Bank = bank.Length == 0 ? null : bank,
            };
            running = new CancellationTokenSource();
            CancellationToken token = running.Token;
            latest = null;
            finishedFolder = null;
            progressBar.Value = 0;
            ShowStatus("Starting...", SystemColors.ControlText);
            SetInputsEnabled(false);
            UpdateButtons();
            cancelButton.Focus();
            progressTimer.Start();

            Thread worker = new Thread(() =>
            {
                JobResult result = job.Run(token, progress => latest = progress);
                OnWindowThread(() => Finished(job, result));
            });
            worker.IsBackground = true;
            worker.Start();
        }

        private void StopCopy()
        {
            if (running == null) return;
            running.Cancel();
            ShowStatus("Stopping...", SystemColors.ControlText);
            cancelButton.Enabled = false;
        }

        private void ShowProgress()
        {
            CopyProgress progress = latest;
            if (progress == null || running == null || running.IsCancellationRequested) return;
            progressBar.Value = (int)(progress.Overall * progressBar.Maximum);
            string step;
            switch (progress.Step)
            {
                case CopyStep.Reading: step = "Reading the file list"; break;
                case CopyStep.Comparing: step = "Comparing with the files already there"; break;
                case CopyStep.Copying: step = "Copying"; break;
                default: step = "Checking what was written"; break;
            }
            if (progress.Step != CopyStep.Reading)
                step += ": " + Sizes.Text(progress.StepDone) + " of " + Sizes.Text(progress.StepTotal);
            ShowStatus(step + "\n" + progress.File, SystemColors.ControlText);
        }

        private void Finished(Job job, JobResult result)
        {
            progressTimer.Stop();
            running.Dispose();
            running = null;
            SetInputsEnabled(true);
            RefreshDrives();

            string text = result.Message;
            Color color = Bad;
            if (result.Outcome == Outcome.Ready)
            {
                progressBar.Value = progressBar.Maximum;
                finishedFolder = TargetLayout.For(job.To).Root;
                color = Good;
            }
            else if (result.Outcome == Outcome.Cancelled)
            {
                color = SystemColors.ControlText;
            }
            ShowStatus(text, color);
            if (result.Note != null) note.Text = result.Note;
            UpdateButtons();
            if (closeWhenStopped) Close();
        }

        private void ShowStatus(string text, Color color)
        {
            status.Text = text;
            status.ForeColor = color;
            note.Text = "";
        }

        // Closing while files are being written first stops the copy, so that no half file is left.
        protected override void OnFormClosing(FormClosingEventArgs e)
        {
            base.OnFormClosing(e);
            if (running == null) return;
            e.Cancel = true;
            if (closeWhenStopped) return;
            if (MessageBox.Show(this, "The copy is not finished. Stop it and close?", Text, MessageBoxButtons.YesNo,
                                MessageBoxIcon.Question, MessageBoxDefaultButton.Button2) != DialogResult.Yes)
                return;
            if (running == null)
            {
                e.Cancel = false;
                return;
            }
            closeWhenStopped = true;
            StopCopy();
        }
    }
}
