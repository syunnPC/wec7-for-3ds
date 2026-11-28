// SPDX-FileCopyrightText: 2026 syunnPC
// SPDX-License-Identifier: LicenseRef-WEC7-for-3DS

﻿using System;
using System.Drawing;
using System.IO;
using System.Windows.Forms;

internal sealed class FontEditor : Form
{
    private const int First = 32;
    private const int GlyphCount = 95;
    private const int Rows = 7;
    private const int Columns = 4;
    private const int CellSize = 40;

    private readonly ComboBox glyphs = new ComboBox();
    private readonly TextBox sample = new TextBox();
    private readonly Panel grid = new CanvasPanel();
    private readonly Panel preview = new CanvasPanel();
    private byte[] data = new byte[GlyphCount * Rows];
    private string filePath;
    private bool modified;
    private bool dragging;
    private bool ink;
    private Point lastCell;

    private sealed class CanvasPanel : Panel
    {
        public CanvasPanel()
        {
            DoubleBuffered = true;
            ResizeRedraw = true;
        }
    }

    [STAThread]
    private static void Main(string[] args)
    {
        Application.EnableVisualStyles();
        Application.SetCompatibleTextRenderingDefault(false);
        FontEditor editor = new FontEditor();
        if (args.Length == 1)
            editor.LoadFont(args[0]);
        Application.Run(editor);
    }

    private FontEditor()
    {
        ClientSize = new Size(660, 382);
        MinimumSize = new Size(570, 427);
        AutoScaleMode = AutoScaleMode.Dpi;
        StartPosition = FormStartPosition.CenterScreen;

        MenuStrip menu = new MenuStrip();
        ToolStripMenuItem fileMenu = new ToolStripMenuItem("&File");
        fileMenu.DropDownItems.Add(MenuItem("&New", Keys.Control | Keys.N, delegate { NewFont(); }));
        fileMenu.DropDownItems.Add(MenuItem("&Open…", Keys.Control | Keys.O, delegate { OpenFont(); }));
        fileMenu.DropDownItems.Add(MenuItem("&Save", Keys.Control | Keys.S, delegate { SaveFont(false); }));
        fileMenu.DropDownItems.Add(MenuItem("Save &As…", Keys.Control | Keys.Shift | Keys.S,
            delegate { SaveFont(true); }));
        menu.Items.Add(fileMenu);
        MainMenuStrip = menu;
        Controls.Add(menu);

        Label glyphLabel = new Label();
        glyphLabel.Text = "&Glyph";
        glyphLabel.AutoSize = true;
        glyphLabel.Location = new Point(12, 39);
        Controls.Add(glyphLabel);
        glyphs.DropDownStyle = ComboBoxStyle.DropDownList;
        glyphs.SetBounds(65, 35, 105, 24);
        for (int i = First; i < First + GlyphCount; i++)
            glyphs.Items.Add(String.Format("{0:X2}   {1}", i, i == First ? "Space" : ((char)i).ToString()));
        glyphs.SelectedIndexChanged += delegate { grid.Invalidate(); };
        glyphs.SelectedIndex = 'A' - First;
        Controls.Add(glyphs);

        grid.BackColor = Color.White;
        grid.AccessibleName = "4 by 7 glyph pixel grid";
        grid.SetBounds(12, 75, Columns * CellSize + 1, Rows * CellSize + 1);
        grid.Paint += PaintGrid;
        grid.MouseDown += StartStroke;
        grid.MouseMove += ContinueStroke;
        grid.MouseUp += delegate { dragging = false; };
        grid.MouseCaptureChanged += delegate { dragging = false; };
        Controls.Add(grid);

        Label sampleLabel = new Label();
        sampleLabel.Text = "&Preview text";
        sampleLabel.AutoSize = true;
        sampleLabel.Location = new Point(190, 39);
        Controls.Add(sampleLabel);
        sample.Text = "Sphinx of black quartz, judge my vow! 0123456789";
        sample.SetBounds(270, 35, 378, 24);
        sample.Anchor = AnchorStyles.Top | AnchorStyles.Left | AnchorStyles.Right;
        sample.TextChanged += delegate { preview.Invalidate(); };
        Controls.Add(sample);

        preview.BackColor = Color.White;
        preview.SetBounds(190, 75, 458, 281);
        preview.Anchor = AnchorStyles.Top | AnchorStyles.Left | AnchorStyles.Right | AnchorStyles.Bottom;
        preview.BorderStyle = BorderStyle.FixedSingle;
        preview.Paint += PaintPreview;
        Controls.Add(preview);

        RefreshTitle();
    }

    private static ToolStripMenuItem MenuItem(string name, Keys shortcut, EventHandler click)
    {
        ToolStripMenuItem item = new ToolStripMenuItem(name, null, click);
        item.ShortcutKeys = shortcut;
        return item;
    }

    private void RefreshTitle()
    {
        Text = (filePath == null ? "Untitled" : Path.GetFileName(filePath))
            + (modified ? " *" : "") + " - Console Font Editor";
    }

    private void SetDocument(byte[] rows, string path)
    {
        data = rows;
        filePath = path;
        modified = false;
        grid.Invalidate();
        preview.Invalidate();
        RefreshTitle();
    }

    private bool CanReplaceDocument()
    {
        if (!modified)
            return true;

        DialogResult choice = MessageBox.Show(this, "Save your changes to the current font?", "Console Font Editor",
            MessageBoxButtons.YesNoCancel, MessageBoxIcon.Question);
        return choice == DialogResult.No || (choice == DialogResult.Yes && SaveFont(false));
    }

    protected override void OnFormClosing(FormClosingEventArgs e)
    {
        base.OnFormClosing(e);
        if (!e.Cancel)
            e.Cancel = !CanReplaceDocument();
    }

    private void NewFont()
    {
        if (CanReplaceDocument())
            SetDocument(new byte[GlyphCount * Rows], null);
    }

    private void OpenFont()
    {
        if (!CanReplaceDocument())
            return;

        using (OpenFileDialog dialog = new OpenFileDialog())
        {
            dialog.Filter = "Console font (*.bin)|*.bin|All files (*.*)|*.*";
            if (dialog.ShowDialog(this) == DialogResult.OK)
                LoadFont(dialog.FileName);
        }
    }

    private void LoadFont(string path)
    {
        try
        {
            path = Path.GetFullPath(path);
            using (FileStream stream = File.OpenRead(path))
            {
                byte[] rows = new byte[GlyphCount * Rows];
                if (stream.Length != rows.Length)
                    throw new InvalidDataException("A console font must be exactly 665 bytes.");
                for (int i = 0; i < rows.Length; i++)
                {
                    int value = stream.ReadByte();
                    if (value < 0 || value > 15)
                        throw new InvalidDataException("Every glyph row must use only the low four bits.");
                    rows[i] = (byte)value;
                }
                SetDocument(rows, path);
            }
        }
        catch (Exception error)
        {
            MessageBox.Show(this, error.Message, "Unable to open font", MessageBoxButtons.OK, MessageBoxIcon.Error);
        }
    }

    private bool SaveFont(bool prompt)
    {
        string path = filePath;
        if (prompt || path == null)
        {
            using (SaveFileDialog dialog = new SaveFileDialog())
            {
                dialog.Filter = "Console font (*.bin)|*.bin|All files (*.*)|*.*";
                dialog.DefaultExt = "bin";
                dialog.FileName = path ?? "ConsoleFont.bin";
                if (dialog.ShowDialog(this) != DialogResult.OK)
                    return false;
                path = dialog.FileName;
            }
        }
        string temporary = null;
        try
        {
            string stagingPath = Path.Combine(Path.GetDirectoryName(Path.GetFullPath(path)), Path.GetRandomFileName());
            using (FileStream stream = new FileStream(stagingPath, FileMode.CreateNew, FileAccess.Write))
            {
                temporary = stagingPath;
                stream.Write(data, 0, data.Length);
            }

            if (File.Exists(path))
                File.Replace(temporary, path, null);
            else
                File.Move(temporary, path);
            temporary = null;
            filePath = path;
            modified = false;
            RefreshTitle();
            return true;
        }
        catch (Exception error)
        {
            MessageBox.Show(this, error.Message, "Unable to save font", MessageBoxButtons.OK, MessageBoxIcon.Error);
            return false;
        }
        finally
        {
            if (temporary != null)
            {
                try { File.Delete(temporary); }
                catch (IOException) { }
                catch (UnauthorizedAccessException) { }
            }
        }
    }

    private static int Mask(int column)
    {
        return 1 << (Columns - 1 - column);
    }

    private void PaintGrid(object sender, PaintEventArgs e)
    {
        int offset = glyphs.SelectedIndex * Rows;
        for (int row = 0; row < Rows; row++)
            for (int column = 0; column < Columns; column++)
                if ((data[offset + row] & Mask(column)) != 0)
                    e.Graphics.FillRectangle(Brushes.Black, column * CellSize, row * CellSize, CellSize, CellSize);

        for (int column = 0; column <= Columns; column++)
            e.Graphics.DrawLine(Pens.Gray, column * CellSize, 0, column * CellSize, Rows * CellSize);
        for (int row = 0; row <= Rows; row++)
            e.Graphics.DrawLine(Pens.Gray, 0, row * CellSize, Columns * CellSize, row * CellSize);
    }

    private void PaintPreview(object sender, PaintEventArgs e)
    {
        const int scale = 3;
        const int margin = 8;
        int x = margin;
        int y = margin;
        foreach (char character in sample.Text)
        {
            if (x + Columns * scale + margin > preview.ClientSize.Width)
            {
                x = margin;
                y += (Rows + 2) * scale;
            }
            if (y >= preview.ClientSize.Height)
                break;

            int glyph = character - First;
            if (glyph < 0 || glyph >= GlyphCount)
                glyph = '?' - First;
            for (int row = 0; row < Rows; row++)
                for (int column = 0; column < Columns; column++)
                    if ((data[glyph * Rows + row] & Mask(column)) != 0)
                        e.Graphics.FillRectangle(Brushes.Black, x + column * scale, y + row * scale, scale, scale);
            x += (Columns + 1) * scale;
        }
    }

    private static bool FindCell(MouseEventArgs e, out Point cell)
    {
        cell = new Point(e.X / CellSize, e.Y / CellSize);
        return e.X >= 0 && e.Y >= 0 && cell.X < Columns && cell.Y < Rows;
    }

    private void StartStroke(object sender, MouseEventArgs e)
    {
        Point cell;
        if (e.Button != MouseButtons.Left || !FindCell(e, out cell))
            return;
        grid.Capture = true;
        dragging = true;
        lastCell = cell;
        ink = (data[glyphs.SelectedIndex * Rows + cell.Y] & Mask(cell.X)) == 0;
        SetPixel(cell.X, cell.Y);
    }

    private void ContinueStroke(object sender, MouseEventArgs e)
    {
        Point cell;
        if (!dragging || !FindCell(e, out cell) || cell == lastCell)
            return;

        // Fill the cells between mouse events, even when the pointer moves quickly.
        int dx = cell.X - lastCell.X;
        int dy = cell.Y - lastCell.Y;
        int steps = Math.Max(Math.Abs(dx), Math.Abs(dy));
        for (int step = 1; step <= steps; step++)
            SetPixel(lastCell.X + (int)Math.Round((double)step * dx / steps),
                lastCell.Y + (int)Math.Round((double)step * dy / steps));
        lastCell = cell;
    }

    private void SetPixel(int column, int row)
    {
        int index = glyphs.SelectedIndex * Rows + row;
        int mask = Mask(column);
        byte value = (byte)(ink ? data[index] | mask : data[index] & ~mask);
        if (value == data[index])
            return;
        data[index] = value;
        if (!modified)
        {
            modified = true;
            RefreshTitle();
        }
        grid.Invalidate();
        preview.Invalidate();
    }
}
