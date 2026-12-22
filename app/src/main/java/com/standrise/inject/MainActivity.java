package com.standrise.inject;

import android.app.Activity;
import android.content.Intent;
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
        lblPkg.setText("Target package name:");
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
        row.setPadding(0, 14, 0, 14);

        Button btnDef = new Button(this);
        btnDef.setText("com.standrise.game");
        btnDef.setOnClickListener(v -> etPkg.setText("com.standrise.game"));

        Button btnScan = new Button(this);
        btnScan.setText("Scan PIDs");
        btnScan.setOnClickListener(v -> scanProcesses());

        row.addView(btnDef);
        row.addView(btnScan);
        root.addView(row);

        Button btnLaunchInject = new Button(this);
        btnLaunchInject.setText("Launch StandRise & Inject ESP");
        btnLaunchInject.setTextSize(16f);
        btnLaunchInject.setOnClickListener(v -> launchAndInject());
        root.addView(btnLaunchInject);

        Button btnInjectOnly = new Button(this);
        btnInjectOnly.setText("Inject Only (already running)");
        btnInjectOnly.setTextSize(14f);
        btnInjectOnly.setOnClickListener(v -> injectOnly());
        root.addView(btnInjectOnly);

        ScrollView scroll = new ScrollView(this);
        tvLog = new TextView(this);
        tvLog.setTextColor(Color.rgb(210, 230, 210));
        tvLog.setTypeface(Typeface.MONOSPACE);
        tvLog.setTextSize(12f);
        tvLog.setPadding(0, 24, 0, 0);
        tvLog.setText("Ready. Tap 'Launch StandRise & Inject ESP' to open the game and inject.\n");
        scroll.addView(tvLog);
        root.addView(scroll);

        setContentView(root);
    }

    private void appendLog(String msg) {
        runOnUiThread(() -> tvLog.append(msg + "\n"));
    }

    private String sanitizedPkg() {
        return etPkg.getText().toString().trim().replaceAll("[^A-Za-z0-9._-]", "");
    }

    private void scanProcesses() {
        new Thread(() -> {
            appendLog("$ su -c ps -A (matching standrise/skitlse)");
            runSu("ps -A | grep -iE 'standrise|skitlse|standoff' || true");
        }).start();
    }

    private void launchAndInject() {
        String pkg = sanitizedPkg();
        if (pkg.isEmpty()) {
            appendLog("Error: enter a valid package name.");
            return;
        }
        appendLog("Launching " + pkg + "...");
        Intent launch = getPackageManager().getLaunchIntentForPackage(pkg);
        if (launch != null) {
            launch.addFlags(Intent.FLAG_ACTIVITY_NEW_TASK);
            startActivity(launch);
        }

        new Thread(() -> {
            if (launch == null) {
                runSu("monkey -p '" + pkg + "' -c android.intent.category.LAUNCHER 1 >/dev/null 2>&1");
            }
            appendLog("Waiting for " + pkg + " + libil2cpp.so...");
            String waitCmd = String.format(
                    "i=0; while [ $i -lt 40 ]; do " +
                    "PID=$(pidof '%s' 2>/dev/null | awk '{print $1}'); " +
                    "if [ -n \"$PID\" ] && grep -q 'libil2cpp.so' /proc/$PID/maps 2>/dev/null && grep -q 'libEGL.so' /proc/$PID/maps 2>/dev/null; then " +
                    "echo \"Ready PID=$PID\"; break; fi; " +
                    "sleep 0.5; i=$((i+1)); done", pkg);
            runSu(waitCmd);
            try {
                Thread.sleep(1000);
            } catch (InterruptedException ignored) {
            }
            doInject(pkg);
        }).start();
    }

    private void injectOnly() {
        String pkg = sanitizedPkg();
        if (pkg.isEmpty()) {
            appendLog("Error: enter a valid package name.");
            return;
        }
        new Thread(() -> doInject(pkg)).start();
    }

    private void doInject(String pkg) {
        String nativeDir = getApplicationInfo().nativeLibraryDir;
        String injectorPath = nativeDir + "/libstandrise_injector.so";
        String espSoSrc = nativeDir + "/libstandrise_esp.so";
        String espSoDst = "/data/local/tmp/libstandrise_esp.so";

        String cmd = String.format(
                "cp '%s' '%s' && chmod 755 '%s' && (chcon u:object_r:apk_data_file:s0 '%s' 2>/dev/null || true) && '%s' '%s' '%s'",
                espSoSrc, espSoDst, espSoDst, espSoDst, injectorPath, pkg, espSoDst);

        appendLog("Injecting into '" + pkg + "'...");
        runSu(cmd);
    }

    private int runSu(String cmd) {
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
            return code;
        } catch (Exception e) {
            appendLog("Exception: " + e.getMessage());
            return -1;
        }
    }
}
