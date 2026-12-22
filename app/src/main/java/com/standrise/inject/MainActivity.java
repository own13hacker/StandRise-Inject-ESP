package com.standrise.inject;

import android.app.Activity;
import android.graphics.Color;
import android.graphics.Typeface;
import android.os.Bundle;
import android.widget.Button;
import android.widget.EditText;
import android.widget.LinearLayout;
import android.widget.ScrollView;
import android.widget.TextView;

import java.io.BufferedReader;
import java.io.InputStreamReader;

public class MainActivity extends Activity {

    private EditText etPkg;
    private TextView tvLog;

    @Override
    protected void onCreate(Bundle savedInstanceState) {
        super.onCreate(savedInstanceState);

        LinearLayout root = new LinearLayout(this);
        root.setOrientation(LinearLayout.VERTICAL);
        root.setBackgroundColor(Color.rgb(18, 20, 26));
        root.setPadding(44, 60, 44, 44);

        TextView title = new TextView(this);
        title.setText("StandRise 1.0.0F5 Injector");
        title.setTextColor(Color.rgb(0, 255, 190));
        title.setTextSize(20f);
        root.addView(title);

        TextView sub = new TextView(this);
        sub.setText("Internal ImGui ESP (Box + Skeleton) | arm64-v8a | Root ptrace");
        sub.setTextColor(Color.rgb(160, 170, 185));
        sub.setTextSize(13f);
        sub.setPadding(0, 6, 0, 24);
        root.addView(sub);

        TextView lblPkg = new TextView(this);
        lblPkg.setText("Target package name or substring:");
        lblPkg.setTextColor(Color.WHITE);
        lblPkg.setTextSize(14f);
        root.addView(lblPkg);

        etPkg = new EditText(this);
        etPkg.setText("com.standrise.game");
        etPkg.setTextColor(Color.WHITE);
        etPkg.setBackgroundColor(Color.rgb(30, 34, 44));
        etPkg.setPadding(24, 18, 24, 18);
        root.addView(etPkg);

        LinearLayout row = new LinearLayout(this);
        row.setOrientation(LinearLayout.HORIZONTAL);
        row.setPadding(0, 16, 0, 16);

        Button btnSkitlse = new Button(this);
        btnSkitlse.setText("skitlse");
        btnSkitlse.setOnClickListener(v -> etPkg.setText("skitlse"));

        Button btnStandrise = new Button(this);
        btnStandrise.setText("standrise");
        btnStandrise.setOnClickListener(v -> etPkg.setText("standrise"));

        Button btnScan = new Button(this);
        btnScan.setText("Scan PIDs");
        btnScan.setOnClickListener(v -> scanProcesses());

        row.addView(btnSkitlse);
        row.addView(btnStandrise);
        row.addView(btnScan);
        root.addView(row);

        Button btnInject = new Button(this);
        btnInject.setText("Inject ESP into Game");
        btnInject.setTextSize(16f);
        btnInject.setOnClickListener(v -> injectEsp());
        root.addView(btnInject);

        ScrollView scroll = new ScrollView(this);
        tvLog = new TextView(this);
        tvLog.setTextColor(Color.rgb(210, 230, 210));
        tvLog.setTypeface(Typeface.MONOSPACE);
        tvLog.setTextSize(12f);
        tvLog.setPadding(0, 24, 0, 0);
        tvLog.setText("Ready. Launch StandRise first, then tap 'Inject ESP into Game'.\n");
        scroll.addView(tvLog);
        root.addView(scroll);

        setContentView(root);
    }

    private void appendLog(String msg) {
        runOnUiThread(() -> tvLog.append(msg + "\n"));
    }

    private void scanProcesses() {
        new Thread(() -> {
            appendLog("$ su -c ps -A (matching skitlse/standrise/standoff)");
            runSu("ps -A | grep -iE 'skitlse|standrise|standoff|axlebolt' || true");
        }).start();
    }

    private void injectEsp() {
        String raw = etPkg.getText().toString().trim();
        String pkg = raw.replaceAll("[^A-Za-z0-9._-]", "");
        if (pkg.isEmpty()) {
            appendLog("Error: enter a valid package substring.");
            return;
        }
        String nativeDir = getApplicationInfo().nativeLibraryDir;
        String injectorPath = nativeDir + "/libstandrise_injector.so";
        String espSoSrc = nativeDir + "/libstandrise_esp.so";
        String espSoDst = "/data/local/tmp/libstandrise_esp.so";

        String cmd = String.format(
                "cp '%s' '%s' && chmod 755 '%s' && (chcon u:object_r:apk_data_file:s0 '%s' 2>/dev/null || true) && '%s' '%s' '%s'",
                espSoSrc, espSoDst, espSoDst, espSoDst, injectorPath, pkg, espSoDst);

        new Thread(() -> {
            appendLog("Injecting into '" + pkg + "'...");
            runSu(cmd);
        }).start();
    }

    private void runSu(String cmd) {
        try {
            Process p = new ProcessBuilder("su", "-c", cmd)
                    .redirectErrorStream(true)
                    .start();
            try (BufferedReader br = new BufferedReader(new InputStreamReader(p.getInputStream()))) {
                String line;
                while ((line = br.readLine()) != null) {
                    appendLog("  " + line);
                }
            }
            int code = p.waitFor();
            appendLog("Exit code: " + code);
        } catch (Exception e) {
            appendLog("Exception: " + e.getMessage());
        }
    }
}
