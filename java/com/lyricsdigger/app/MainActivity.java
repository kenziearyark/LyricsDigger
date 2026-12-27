package com.lyricsdigger.app;

import android.Manifest;
import android.app.Activity;
import android.app.AlertDialog;
import android.content.ActivityNotFoundException;
import android.content.Intent;
import android.content.pm.PackageManager;
import android.graphics.Typeface;
import android.net.Uri;
import android.os.Build;
import android.os.Bundle;
import android.os.Environment;
import android.provider.DocumentsContract;
import android.provider.Settings;
import android.text.InputType;
import android.util.TypedValue;
import android.view.Gravity;
import android.view.View;
import android.widget.Button;
import android.widget.EditText;
import android.widget.LinearLayout;
import android.widget.ProgressBar;
import android.widget.ScrollView;
import android.widget.TextView;
import android.widget.Toast;

import java.io.ByteArrayOutputStream;
import java.io.File;
import java.io.InputStream;
import java.net.HttpURLConnection;
import java.net.URL;
import java.nio.charset.StandardCharsets;

public class MainActivity extends Activity {
    private static final int REQ_PICK_FOLDER = 1001;
    private static final int REQ_STORAGE_PERM = 1002;
    private static final int MAX_HTTP_BYTES = 4 * 1024 * 1024;
    private static final int MAX_LOG_CHARS = 32000;

    static {
        System.loadLibrary("lyricsdigger");
    }

    private native int[] nativeScanFolder(byte[] folderUtf8);
    private static native void nativeCancel();

    private TextView pathView;
    private TextView statusView;
    private TextView logView;
    private ScrollView logScroll;
    private ProgressBar progressBar;
    private Button permBtn;
    private Button pickBtn;
    private Button scanBtn;

    private String selectedFolder = "";
    private volatile boolean scanning = false;
    private final StringBuilder logBuf = new StringBuilder();

    @Override
    protected void onCreate(Bundle savedInstanceState) {
        super.onCreate(savedInstanceState);

        File defaultMusic = Environment.getExternalStoragePublicDirectory(Environment.DIRECTORY_MUSIC);
        if (defaultMusic != null && defaultMusic.isDirectory()) {
            selectedFolder = defaultMusic.getAbsolutePath();
        } else {
            selectedFolder = Environment.getExternalStorageDirectory().getAbsolutePath();
        }

        buildUi();
        updatePermissionUi();
    }

    @Override
    protected void onResume() {
        super.onResume();
        updatePermissionUi();
    }

    @Override
    protected void onDestroy() {
        if (scanning) nativeCancel();
        super.onDestroy();
    }

    private int dp(int v) {
        return (int) TypedValue.applyDimension(
            TypedValue.COMPLEX_UNIT_DIP, v, getResources().getDisplayMetrics());
    }

    private void buildUi() {
        LinearLayout root = new LinearLayout(this);
        root.setOrientation(LinearLayout.VERTICAL);
        root.setPadding(dp(16), dp(16), dp(16), dp(16));

        TextView subtitle = new TextView(this);
        subtitle.setText("Scans .mp3, .flac, .dsf for Enhanced LRC (lrc.red, lrclib.net)");
        subtitle.setTextSize(13);
        root.addView(subtitle);

        pathView = new TextView(this);
        pathView.setText("Folder: " + selectedFolder);
        pathView.setTextSize(13);
        pathView.setPadding(0, dp(10), 0, dp(10));
        root.addView(pathView);

        permBtn = new Button(this);
        permBtn.setText("Grant All Files Access");
        permBtn.setOnClickListener(v -> requestStoragePermission());
        root.addView(permBtn);

        LinearLayout row = new LinearLayout(this);
        row.setOrientation(LinearLayout.HORIZONTAL);
        row.setPadding(0, dp(6), 0, dp(6));

        pickBtn = new Button(this);
        pickBtn.setText("Pick Folder");
        pickBtn.setOnClickListener(v -> openFolderPicker());
        LinearLayout.LayoutParams lp1 = new LinearLayout.LayoutParams(0, LinearLayout.LayoutParams.WRAP_CONTENT, 1f);
        lp1.rightMargin = dp(8);
        row.addView(pickBtn, lp1);

        scanBtn = new Button(this);
        scanBtn.setText("Scan");
        scanBtn.setOnClickListener(v -> onScanOrStop());
        LinearLayout.LayoutParams lp2 = new LinearLayout.LayoutParams(0, LinearLayout.LayoutParams.WRAP_CONTENT, 1f);
        row.addView(scanBtn, lp2);
        root.addView(row);

        progressBar = new ProgressBar(this, null, android.R.attr.progressBarStyleHorizontal);
        progressBar.setIndeterminate(false);
        progressBar.setMax(1);
        progressBar.setProgress(0);
        root.addView(progressBar);

        statusView = new TextView(this);
        statusView.setText("Idle");
        statusView.setTextSize(13);
        statusView.setGravity(Gravity.START);
        statusView.setPadding(0, dp(6), 0, dp(6));
        root.addView(statusView);

        logScroll = new ScrollView(this);
        logView = new TextView(this);
        logView.setTypeface(Typeface.MONOSPACE);
        logView.setTextSize(11);
        logView.setTextIsSelectable(true);
        logScroll.addView(logView);
        LinearLayout.LayoutParams logLp = new LinearLayout.LayoutParams(
            LinearLayout.LayoutParams.MATCH_PARENT, 0, 1f);
        root.addView(logScroll, logLp);

        setContentView(root);
    }

    private boolean hasStoragePermission() {
        if (Build.VERSION.SDK_INT >= 30) {
            return Environment.isExternalStorageManager();
        }
        return checkSelfPermission(Manifest.permission.WRITE_EXTERNAL_STORAGE)
            == PackageManager.PERMISSION_GRANTED;
    }

    private void updatePermissionUi() {
        permBtn.setVisibility(hasStoragePermission() ? View.GONE : View.VISIBLE);
    }

    private void requestStoragePermission() {
        if (Build.VERSION.SDK_INT >= 30) {
            try {
                Intent i = new Intent(Settings.ACTION_MANAGE_APP_ALL_FILES_ACCESS_PERMISSION,
                    Uri.parse("package:" + getPackageName()));
                startActivity(i);
            } catch (ActivityNotFoundException e) {
                startActivity(new Intent(Settings.ACTION_MANAGE_ALL_FILES_ACCESS_PERMISSION));
            }
        } else {
            requestPermissions(new String[]{
                Manifest.permission.READ_EXTERNAL_STORAGE,
                Manifest.permission.WRITE_EXTERNAL_STORAGE
            }, REQ_STORAGE_PERM);
        }
    }

    private void openFolderPicker() {
        Intent i = new Intent(Intent.ACTION_OPEN_DOCUMENT_TREE);
        try {
            startActivityForResult(i, REQ_PICK_FOLDER);
        } catch (ActivityNotFoundException e) {
            showPathInputDialog();
        }
    }

    private void showPathInputDialog() {
        final EditText input = new EditText(this);
        input.setInputType(InputType.TYPE_CLASS_TEXT);
        input.setText(selectedFolder);
        new AlertDialog.Builder(this)
            .setTitle("Enter folder path")
            .setView(input)
            .setPositiveButton("OK", (d, w) -> setFolder(input.getText().toString().trim()))
            .setNegativeButton("Cancel", null)
            .show();
    }

    private void setFolder(String path) {
        if (path != null && !path.isEmpty()) {
            selectedFolder = path;
            pathView.setText("Folder: " + selectedFolder);
        }
    }

    private String resolveTreeUri(Uri treeUri) {
        String docId = DocumentsContract.getTreeDocumentId(treeUri);
        if (docId == null) return null;
        int colon = docId.indexOf(':');
        if (colon < 0) return null;
        String vol = docId.substring(0, colon);
        String rel = docId.substring(colon + 1);
        String base = "primary".equalsIgnoreCase(vol)
            ? Environment.getExternalStorageDirectory().getAbsolutePath()
            : "/storage/" + vol;
        File f = rel.isEmpty() ? new File(base) : new File(base, rel);
        return f.isDirectory() ? f.getAbsolutePath() : null;
    }

    @Override
    protected void onActivityResult(int requestCode, int resultCode, Intent data) {
        super.onActivityResult(requestCode, resultCode, data);
        if (requestCode == REQ_PICK_FOLDER && resultCode == RESULT_OK && data != null && data.getData() != null) {
            String resolved = resolveTreeUri(data.getData());
            if (resolved != null) {
                setFolder(resolved);
            } else {
                Toast.makeText(this, "Unsupported folder URI; enter path manually.", Toast.LENGTH_LONG).show();
                showPathInputDialog();
            }
        }
    }

    @Override
    public void onRequestPermissionsResult(int requestCode, String[] permissions, int[] grantResults) {
        super.onRequestPermissionsResult(requestCode, permissions, grantResults);
        updatePermissionUi();
    }

    private void onScanOrStop() {
        if (scanning) {
            nativeCancel();
            scanBtn.setEnabled(false);
            statusView.setText("Stopping...");
            return;
        }
        if (!hasStoragePermission()) {
            requestStoragePermission();
            return;
        }
        File dir = new File(selectedFolder);
        if (!dir.isDirectory()) {
            Toast.makeText(this, "Folder does not exist: " + selectedFolder, Toast.LENGTH_LONG).show();
            return;
        }

        scanning = true;
        pickBtn.setEnabled(false);
        scanBtn.setText("Stop");
        progressBar.setMax(1);
        progressBar.setProgress(0);
        logBuf.setLength(0);
        logView.setText("");
        statusView.setText("Scanning...");

        final byte[] folderUtf8 = selectedFolder.getBytes(StandardCharsets.UTF_8);
        new Thread(() -> {
            final int[] res = nativeScanFolder(folderUtf8);
            runOnUiThread(() -> {
                scanning = false;
                pickBtn.setEnabled(true);
                scanBtn.setEnabled(true);
                scanBtn.setText("Scan");
                if (res != null && res.length >= 6) {
                    String prefix = res[5] != 0 ? "Cancelled — " : "Done — ";
                    statusView.setText(prefix + "Total: " + res[0]
                        + " | Saved: " + res[1]
                        + " | Skipped: " + res[2]
                        + " | Miss: " + res[3]
                        + " | Err: " + res[4]);
                } else {
                    statusView.setText("Finished");
                }
            });
        }, "ld-scan").start();
    }

    // Called from C++ via JNI on the background scan thread.
    @SuppressWarnings("unused")
    private void onNativeProgress(int done, int total, int saved, int skipped, int missed, byte[] msgUtf8) {
        final String msg = new String(msgUtf8, StandardCharsets.UTF_8);
        runOnUiThread(() -> {
            progressBar.setMax(Math.max(1, total));
            progressBar.setProgress(done);
            statusView.setText(done + "/" + total
                + " | Saved: " + saved
                + " | Skipped: " + skipped
                + " | Miss: " + missed);
            logBuf.append(msg).append('\n');
            if (logBuf.length() > MAX_LOG_CHARS) {
                logBuf.delete(0, logBuf.length() - MAX_LOG_CHARS);
            }
            logView.setText(logBuf.toString());
            logScroll.post(() -> logScroll.fullScroll(View.FOCUS_DOWN));
        });
    }

    // Returns [4-byte BE HTTP status][body bytes], using platform TLS and system CA certs.
    @SuppressWarnings("unused")
    private byte[] httpGetBytes(byte[] urlUtf8, byte[] uaUtf8) {
        HttpURLConnection conn = null;
        try {
            String url = new String(urlUtf8, StandardCharsets.UTF_8);
            String ua = new String(uaUtf8, StandardCharsets.UTF_8);
            conn = (HttpURLConnection) new URL(url).openConnection();
            conn.setRequestMethod("GET");
            conn.setConnectTimeout(10000);
            conn.setReadTimeout(15000);
            conn.setInstanceFollowRedirects(true);
            conn.setRequestProperty("User-Agent", ua);
            conn.setRequestProperty("Accept", "application/json, text/plain, */*");

            int code = conn.getResponseCode();
            InputStream is = (code >= 200 && code < 400) ? conn.getInputStream() : conn.getErrorStream();
            ByteArrayOutputStream out = new ByteArrayOutputStream();
            out.write((code >> 24) & 0xFF);
            out.write((code >> 16) & 0xFF);
            out.write((code >> 8) & 0xFF);
            out.write(code & 0xFF);
            if (is != null) {
                try {
                    byte[] buf = new byte[8192];
                    int total = 0;
                    int r;
                    while ((r = is.read(buf)) != -1) {
                        total += r;
                        if (total > MAX_HTTP_BYTES) break;
                        out.write(buf, 0, r);
                    }
                } finally {
                    is.close();
                }
            }
            return out.toByteArray();
        } catch (Exception e) {
            return new byte[]{0, 0, 0, 0};
        } finally {
            if (conn != null) conn.disconnect();
        }
    }
}
