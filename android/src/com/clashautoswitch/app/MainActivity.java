package com.clashautoswitch.app;

import android.Manifest;
import android.app.Activity;
import android.content.Context;
import android.content.pm.PackageManager;
import android.graphics.Color;
import android.graphics.Typeface;
import android.graphics.drawable.GradientDrawable;
import android.graphics.drawable.StateListDrawable;
import android.os.Build;
import android.os.Bundle;
import android.os.Handler;
import android.os.Looper;
import android.text.InputType;
import android.view.Gravity;
import android.view.View;
import android.view.WindowManager;
import android.view.inputmethod.EditorInfo;
import android.view.inputmethod.InputMethodManager;
import android.widget.Button;
import android.widget.EditText;
import android.widget.FrameLayout;
import android.widget.LinearLayout;
import android.widget.ProgressBar;
import android.widget.ScrollView;
import android.widget.TextView;
import android.widget.Toast;

import java.util.List;
import java.util.Locale;

/** Main UI for Clash Auto Select (native Android views, no AndroidX dependency). */
public class MainActivity extends Activity {
    private static final int C_BG = 0xFFF3F5F9;
    private static final int C_CARD = 0xFFFFFFFF;
    private static final int C_BORDER = 0xFFE2E8F0;
    private static final int C_TEXT = 0xFF101828;
    private static final int C_TEXT2 = 0xFF667085;
    private static final int C_TEXT3 = 0xFF98A2B3;
    private static final int C_ACCENT = 0xFF2563EB;
    private static final int C_ACCENT_DARK = 0xFF1D4ED8;
    private static final int C_ACCENT_LIGHT = 0xFFEAF2FF;
    private static final int C_GREEN = 0xFF059669;
    private static final int C_GREEN_DARK = 0xFF047857;
    private static final int C_GREEN_BG = 0xFFECFDF3;
    private static final int C_RED = 0xFFDC2626;
    private static final int C_RED_BG = 0xFFFEF2F2;
    private static final int C_AMBER = 0xFFB45309;
    private static final int C_AMBER_BG = 0xFFFFFAEB;
    private static final int C_STRIP_BG = 0xFFF8FAFC;
    private static final int C_STRIP_BORDER = 0xFFEEF2F7;
    private static final int C_BTN_TEXT = 0xFF344054;

    private final Handler handler = new Handler(Looper.getMainLooper());
    private Prefs.Config uiCfg;

    private TextView badge;
    private TextView tvNode;
    private TextView tvSpeed;
    private TextView tvGroup;
    private TextView tvMode;
    private TextView tvCountdown;
    private TextView tvSub;
    private TextView tvPhase;
    private ProgressBar progress;
    private TextView tvListInfo;
    private TextView tvEmpty;
    private TextView tvHint;
    private LinearLayout nodeContainer;
    private Button btnTest;
    private Button btnPause;
    private Button btnService;
    private Button btnSave;
    private EditText edInterval;
    private EditText edCand;
    private EditText edSize;
    private EditText edUrl;
    private Button btnUnit;
    private Button btnMode;

    private long lastUiVersion = -1;
    private int lastRunning = -1;
    private int lastPaused = -1;
    private int lastRoundActive = -1;
    private int lastConnected = -1;
    private String lastBadgeKey = "";
    private String lastListInfo = "";

    private final Runnable ticker = new Runnable() {
        @Override
        public void run() {
            refreshUi();
            handler.postDelayed(this, 300);
        }
    };

    @Override
    protected void onCreate(Bundle savedInstanceState) {
        super.onCreate(savedInstanceState);
        getWindow().setStatusBarColor(C_BG);
        getWindow().setNavigationBarColor(C_CARD);
        getWindow().addFlags(WindowManager.LayoutParams.FLAG_DRAWS_SYSTEM_BAR_BACKGROUNDS);
        int flags = View.SYSTEM_UI_FLAG_LIGHT_STATUS_BAR;
        if (Build.VERSION.SDK_INT >= 26) flags |= View.SYSTEM_UI_FLAG_LIGHT_NAVIGATION_BAR;
        getWindow().getDecorView().setSystemUiVisibility(flags);
        uiCfg = Prefs.load(this);
        setContentView(buildUi());
        loadPrefsToFields();
        updateSettingsHint();
        if (Build.VERSION.SDK_INT >= 33
                && checkSelfPermission(Manifest.permission.POST_NOTIFICATIONS) != PackageManager.PERMISSION_GRANTED) {
            requestPermissions(new String[]{Manifest.permission.POST_NOTIFICATIONS}, 100);
        }
    }

    @Override
    protected void onResume() {
        super.onResume();
        handler.removeCallbacks(ticker);
        handler.post(ticker);
        if (Prefs.isEnabled(this) && !EngineService.isRunning()) {
            EngineService.sendAction(this, EngineService.ACTION_START);
        }
    }

    @Override
    protected void onPause() {
        handler.removeCallbacks(ticker);
        super.onPause();
    }

    private int dp(float v) {
        return Math.round(v * getResources().getDisplayMetrics().density);
    }

    private GradientDrawable rounded(int color, float radiusDp, int strokeColor, float strokeDp) {
        GradientDrawable g = new GradientDrawable();
        g.setShape(GradientDrawable.RECTANGLE);
        g.setColor(color);
        g.setCornerRadius(dp(radiusDp));
        if (strokeDp > 0) g.setStroke(Math.max(1, dp(strokeDp)), strokeColor);
        return g;
    }

    private StateListDrawable buttonBg(int normal, int pressed, int stroke, float radiusDp, float strokeDp) {
        StateListDrawable s = new StateListDrawable();
        s.addState(new int[]{android.R.attr.state_pressed}, rounded(pressed, radiusDp, stroke, strokeDp));
        s.addState(new int[]{}, rounded(normal, radiusDp, stroke, strokeDp));
        return s;
    }

    private TextView makeText(String text, float sp, int color, boolean bold) {
        TextView tv = new TextView(this);
        tv.setText(text);
        tv.setTextSize(sp);
        tv.setTextColor(color);
        if (bold) tv.setTypeface(Typeface.DEFAULT, Typeface.BOLD);
        tv.setIncludeFontPadding(false);
        return tv;
    }

    private LinearLayout makeCard() {
        LinearLayout card = new LinearLayout(this);
        card.setOrientation(LinearLayout.VERTICAL);
        card.setPadding(dp(16), dp(14), dp(16), dp(14));
        card.setBackground(rounded(C_CARD, 16, C_BORDER, 1));
        LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT, LinearLayout.LayoutParams.WRAP_CONTENT);
        lp.bottomMargin = dp(12);
        card.setLayoutParams(lp);
        return card;
    }

    private EditText makeEdit(int inputType, int widthDp, boolean weight) {
        EditText e = new EditText(this);
        e.setInputType(inputType);
        e.setTextSize(14);
        e.setTextColor(C_TEXT);
        e.setSingleLine(true);
        e.setImeOptions(EditorInfo.IME_ACTION_DONE);
        e.setOnEditorActionListener(new TextView.OnEditorActionListener() {
            @Override
            public boolean onEditorAction(TextView v, int actionId, android.view.KeyEvent event) {
                if (actionId == EditorInfo.IME_ACTION_DONE || actionId == EditorInfo.IME_NULL) {
                    v.clearFocus();
                    InputMethodManager imm = (InputMethodManager) getSystemService(Context.INPUT_METHOD_SERVICE);
                    if (imm != null) imm.hideSoftInputFromWindow(v.getWindowToken(), 0);
                    saveSettings();
                    return true;
                }
                return false;
            }
        });
        e.setBackground(rounded(C_CARD, 8, C_BORDER, 1));
        e.setPadding(dp(10), dp(8), dp(10), dp(8));
        e.setSelectAllOnFocus(false);
        LinearLayout.LayoutParams lp;
        if (weight) {
            lp = new LinearLayout.LayoutParams(0, LinearLayout.LayoutParams.WRAP_CONTENT, 1f);
        } else {
            lp = new LinearLayout.LayoutParams(dp(widthDp), LinearLayout.LayoutParams.WRAP_CONTENT);
        }
        e.setLayoutParams(lp);
        return e;
    }

    private Button makeButton(String text, int normal, int pressed, int stroke, int textColor, float strokeDp) {
        Button b = new Button(this);
        b.setText(text);
        b.setTextSize(13);
        b.setTextColor(textColor);
        b.setTypeface(Typeface.DEFAULT, Typeface.BOLD);
        b.setAllCaps(false);
        b.setSingleLine(true);
        b.setEllipsize(android.text.TextUtils.TruncateAt.END);
        b.setMinWidth(0);
        b.setMinimumWidth(0);
        b.setBackground(buttonBg(normal, pressed, stroke, 10, strokeDp));
        b.setPadding(dp(8), dp(10), dp(8), dp(10));
        b.setStateListAnimator(null);
        return b;
    }

    private void styleButton(Button b, int normal, int pressed, int stroke, int textColor, float strokeDp) {
        b.setTextColor(textColor);
        b.setBackground(buttonBg(normal, pressed, stroke, 10, strokeDp));
        b.setPadding(dp(8), dp(10), dp(8), dp(10));
    }

    private View divider() {
        View v = new View(this);
        v.setBackgroundColor(C_BORDER);
        LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT, Math.max(1, dp(1)));
        lp.topMargin = dp(12);
        lp.bottomMargin = dp(12);
        v.setLayoutParams(lp);
        return v;
    }

    private View buildUi() {
        ScrollView scroll = new ScrollView(this);
        scroll.setBackgroundColor(C_BG);
        scroll.setFillViewport(true);
        scroll.setLayoutParams(new FrameLayout.LayoutParams(
                FrameLayout.LayoutParams.MATCH_PARENT, FrameLayout.LayoutParams.MATCH_PARENT));

        LinearLayout root = new LinearLayout(this);
        root.setOrientation(LinearLayout.VERTICAL);
        root.setPadding(dp(16), dp(14), dp(16), dp(24));
        scroll.addView(root);

        /* Header */
        LinearLayout header = new LinearLayout(this);
        header.setOrientation(LinearLayout.HORIZONTAL);
        header.setGravity(Gravity.TOP);
        LinearLayout.LayoutParams hlp = new LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT, LinearLayout.LayoutParams.WRAP_CONTENT);
        hlp.bottomMargin = dp(12);
        header.setLayoutParams(hlp);
        LinearLayout titleCol = new LinearLayout(this);
        titleCol.setOrientation(LinearLayout.VERTICAL);
        titleCol.setLayoutParams(new LinearLayout.LayoutParams(0, LinearLayout.LayoutParams.WRAP_CONTENT, 1f));
        TextView title = makeText("Clash Auto Select", 23, C_TEXT, true);
        titleCol.addView(title);
        TextView subtitle = makeText("亮屏快速实测前 2 个候选带宽，息屏充电完整测带宽", 12, C_TEXT2, false);
        LinearLayout.LayoutParams slp = new LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT, LinearLayout.LayoutParams.WRAP_CONTENT);
        slp.topMargin = dp(4);
        subtitle.setLayoutParams(slp);
        titleCol.addView(subtitle);
        header.addView(titleCol);
        badge = makeText("● 未连接 Clash", 12, C_TEXT2, true);
        badge.setBackground(rounded(C_RED_BG, 14, 0, 0));
        badge.setPadding(dp(10), dp(5), dp(10), dp(5));
        header.addView(badge);
        root.addView(header);

        /* Status card */
        LinearLayout statusCard = makeCard();
        TextView l1 = makeText("当前节点", 12, C_TEXT2, false);
        statusCard.addView(l1);
        tvNode = makeText("—", 18, C_TEXT, true);
        tvNode.setSingleLine(true);
        tvNode.setEllipsize(android.text.TextUtils.TruncateAt.END);
        LinearLayout.LayoutParams nl = new LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT, LinearLayout.LayoutParams.WRAP_CONTENT);
        nl.topMargin = dp(3);
        tvNode.setLayoutParams(nl);
        statusCard.addView(tvNode);
        tvSpeed = makeText("—", 13, C_TEXT2, false);
        LinearLayout.LayoutParams spl = new LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT, LinearLayout.LayoutParams.WRAP_CONTENT);
        spl.topMargin = dp(4);
        tvSpeed.setLayoutParams(spl);
        statusCard.addView(tvSpeed);
        statusCard.addView(divider());

        LinearLayout cols = new LinearLayout(this);
        cols.setOrientation(LinearLayout.HORIZONTAL);
        cols.setLayoutParams(new LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT, LinearLayout.LayoutParams.WRAP_CONTENT));
        LinearLayout leftCol = new LinearLayout(this);
        leftCol.setOrientation(LinearLayout.VERTICAL);
        leftCol.setLayoutParams(new LinearLayout.LayoutParams(0, LinearLayout.LayoutParams.WRAP_CONTENT, 1.15f));
        leftCol.addView(makeText("当前配置 / 策略组", 12, C_TEXT2, false));
        tvGroup = makeText("—", 15, C_TEXT, true);
        tvGroup.setSingleLine(true);
        tvGroup.setEllipsize(android.text.TextUtils.TruncateAt.END);
        LinearLayout.LayoutParams gl = new LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT, LinearLayout.LayoutParams.WRAP_CONTENT);
        gl.topMargin = dp(4);
        tvGroup.setLayoutParams(gl);
        leftCol.addView(tvGroup);
        tvMode = makeText("等待连接 Clash", 12, C_TEXT2, false);
        LinearLayout.LayoutParams ml = new LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT, LinearLayout.LayoutParams.WRAP_CONTENT);
        ml.topMargin = dp(4);
        tvMode.setLayoutParams(ml);
        leftCol.addView(tvMode);
        cols.addView(leftCol);

        LinearLayout rightCol = new LinearLayout(this);
        rightCol.setOrientation(LinearLayout.VERTICAL);
        LinearLayout.LayoutParams rlp = new LinearLayout.LayoutParams(0, LinearLayout.LayoutParams.WRAP_CONTENT, 1f);
        rlp.leftMargin = dp(10);
        rightCol.setLayoutParams(rlp);
        rightCol.addView(makeText("下次测速", 12, C_TEXT2, false));
        tvCountdown = makeText("--:--", 24, C_TEXT, true);
        LinearLayout.LayoutParams cl = new LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT, LinearLayout.LayoutParams.WRAP_CONTENT);
        cl.topMargin = dp(1);
        tvCountdown.setLayoutParams(cl);
        rightCol.addView(tvCountdown);
        tvSub = makeText("", 11, C_TEXT2, false);
        LinearLayout.LayoutParams sbl = new LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT, LinearLayout.LayoutParams.WRAP_CONTENT);
        sbl.topMargin = dp(3);
        tvSub.setLayoutParams(sbl);
        rightCol.addView(tvSub);
        cols.addView(rightCol);
        statusCard.addView(cols);

        LinearLayout strip = new LinearLayout(this);
        strip.setOrientation(LinearLayout.HORIZONTAL);
        strip.setGravity(Gravity.CENTER_VERTICAL);
        strip.setPadding(dp(10), dp(9), dp(10), dp(9));
        strip.setBackground(rounded(C_STRIP_BG, 10, C_STRIP_BORDER, 1));
        LinearLayout.LayoutParams stlp = new LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT, LinearLayout.LayoutParams.WRAP_CONTENT);
        stlp.topMargin = dp(12);
        strip.setLayoutParams(stlp);
        tvPhase = makeText("准备就绪", 12, C_TEXT, false);
        tvPhase.setSingleLine(true);
        tvPhase.setEllipsize(android.text.TextUtils.TruncateAt.END);
        tvPhase.setLayoutParams(new LinearLayout.LayoutParams(0, LinearLayout.LayoutParams.WRAP_CONTENT, 1f));
        strip.addView(tvPhase);
        progress = new ProgressBar(this, null, android.R.attr.progressBarStyleHorizontal);
        progress.setMax(100);
        progress.setProgress(0);
        progress.setVisibility(View.GONE);
        LinearLayout.LayoutParams plp = new LinearLayout.LayoutParams(dp(88), LinearLayout.LayoutParams.WRAP_CONTENT);
        plp.leftMargin = dp(8);
        progress.setLayoutParams(plp);
        try {
            if (progress.getProgressDrawable() != null) {
                progress.getProgressDrawable().setColorFilter(C_ACCENT, android.graphics.PorterDuff.Mode.SRC_IN);
            }
        } catch (Exception ignored) {
        }
        strip.addView(progress);
        statusCard.addView(strip);
        root.addView(statusCard);

        /* Action buttons */
        LinearLayout actions = new LinearLayout(this);
        actions.setOrientation(LinearLayout.HORIZONTAL);
        LinearLayout.LayoutParams alp = new LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT, LinearLayout.LayoutParams.WRAP_CONTENT);
        alp.bottomMargin = dp(12);
        actions.setLayoutParams(alp);
        btnTest = makeButton("立即测速并切换", C_ACCENT, C_ACCENT_DARK, C_ACCENT, Color.WHITE, 0);
        LinearLayout.LayoutParams b1 = new LinearLayout.LayoutParams(0, LinearLayout.LayoutParams.WRAP_CONTENT, 1.35f);
        b1.rightMargin = dp(6);
        actions.addView(btnTest, b1);
        btnPause = makeButton("暂停自动测速", C_CARD, 0xFFF1F5F9, C_BORDER, C_BTN_TEXT, 1);
        LinearLayout.LayoutParams b2 = new LinearLayout.LayoutParams(0, LinearLayout.LayoutParams.WRAP_CONTENT, 1.05f);
        b2.rightMargin = dp(6);
        actions.addView(btnPause, b2);
        btnService = makeButton("停止服务", C_CARD, 0xFFF1F5F9, C_BORDER, C_BTN_TEXT, 1);
        LinearLayout.LayoutParams b3 = new LinearLayout.LayoutParams(0, LinearLayout.LayoutParams.WRAP_CONTENT, 0.9f);
        actions.addView(btnService, b3);
        root.addView(actions);

        /* Settings card */
        LinearLayout setCard = makeCard();
        TextView setTitle = makeText("测速设置", 16, C_TEXT, true);
        LinearLayout.LayoutParams stl = new LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT, LinearLayout.LayoutParams.WRAP_CONTENT);
        stl.bottomMargin = dp(8);
        setTitle.setLayoutParams(stl);
        setCard.addView(setTitle);

        LinearLayout rowInterval = new LinearLayout(this);
        rowInterval.setOrientation(LinearLayout.HORIZONTAL);
        rowInterval.setGravity(Gravity.CENTER_VERTICAL);
        LinearLayout.LayoutParams ril = new LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT, LinearLayout.LayoutParams.WRAP_CONTENT);
        ril.bottomMargin = dp(8);
        rowInterval.setLayoutParams(ril);
        TextView lInterval = makeText("测速间隔", 13, C_TEXT2, false);
        lInterval.setLayoutParams(new LinearLayout.LayoutParams(dp(94), LinearLayout.LayoutParams.WRAP_CONTENT));
        rowInterval.addView(lInterval);
        edInterval = makeEdit(InputType.TYPE_CLASS_NUMBER, 76, false);
        rowInterval.addView(edInterval);
        TextView uSec = makeText("秒", 12, C_TEXT2, false);
        LinearLayout.LayoutParams usl = new LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.WRAP_CONTENT, LinearLayout.LayoutParams.WRAP_CONTENT);
        usl.leftMargin = dp(6);
        uSec.setLayoutParams(usl);
        rowInterval.addView(uSec);
        TextView tInterval = makeText("5–86400 秒，默认 60", 11, C_TEXT3, false);
        tInterval.setGravity(Gravity.END);
        tInterval.setSingleLine(true);
        tInterval.setEllipsize(android.text.TextUtils.TruncateAt.END);
        LinearLayout.LayoutParams til = new LinearLayout.LayoutParams(0, LinearLayout.LayoutParams.WRAP_CONTENT, 1f);
        til.leftMargin = dp(8);
        tInterval.setLayoutParams(til);
        rowInterval.addView(tInterval);
        setCard.addView(rowInterval);

        LinearLayout rowCand = new LinearLayout(this);
        rowCand.setOrientation(LinearLayout.HORIZONTAL);
        rowCand.setGravity(Gravity.CENTER_VERTICAL);
        LinearLayout.LayoutParams rcl = new LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT, LinearLayout.LayoutParams.WRAP_CONTENT);
        rcl.bottomMargin = dp(8);
        rowCand.setLayoutParams(rcl);
        TextView lCand = makeText("候选数", 13, C_TEXT2, false);
        lCand.setLayoutParams(new LinearLayout.LayoutParams(dp(94), LinearLayout.LayoutParams.WRAP_CONTENT));
        rowCand.addView(lCand);
        edCand = makeEdit(InputType.TYPE_CLASS_NUMBER, 76, false);
        rowCand.addView(edCand);
        TextView uCand = makeText("个", 12, C_TEXT2, false);
        LinearLayout.LayoutParams ucl = new LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.WRAP_CONTENT, LinearLayout.LayoutParams.WRAP_CONTENT);
        ucl.leftMargin = dp(6);
        uCand.setLayoutParams(ucl);
        rowCand.addView(uCand);
        TextView tCand = makeText("延迟最短的前 N 个进入带宽测速", 11, C_TEXT3, false);
        tCand.setGravity(Gravity.END);
        tCand.setSingleLine(true);
        tCand.setEllipsize(android.text.TextUtils.TruncateAt.END);
        LinearLayout.LayoutParams tcl = new LinearLayout.LayoutParams(0, LinearLayout.LayoutParams.WRAP_CONTENT, 1f);
        tcl.leftMargin = dp(8);
        tCand.setLayoutParams(tcl);
        rowCand.addView(tCand);
        setCard.addView(rowCand);

        LinearLayout rowMode = new LinearLayout(this);
        rowMode.setOrientation(LinearLayout.HORIZONTAL);
        rowMode.setGravity(Gravity.CENTER_VERTICAL);
        LinearLayout.LayoutParams rml = new LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT, LinearLayout.LayoutParams.WRAP_CONTENT);
        rml.bottomMargin = dp(8);
        rowMode.setLayoutParams(rml);
        TextView lMode = makeText("测速方式", 13, C_TEXT2, false);
        lMode.setLayoutParams(new LinearLayout.LayoutParams(dp(94), LinearLayout.LayoutParams.WRAP_CONTENT));
        rowMode.addView(lMode);
        btnMode = makeButton("智能", C_CARD, 0xFFF1F5F9, C_BORDER, C_TEXT, 1);
        LinearLayout.LayoutParams bml = new LinearLayout.LayoutParams(dp(110), LinearLayout.LayoutParams.WRAP_CONTENT);
        btnMode.setLayoutParams(bml);
        btnMode.setPadding(dp(6), dp(8), dp(6), dp(8));
        rowMode.addView(btnMode);
        TextView tMode = makeText("智能：平时快速测前 2 个候选带宽，息屏充电测全部", 11, C_TEXT3, false);
        tMode.setGravity(Gravity.END);
        tMode.setSingleLine(true);
        tMode.setEllipsize(android.text.TextUtils.TruncateAt.END);
        LinearLayout.LayoutParams tml = new LinearLayout.LayoutParams(0, LinearLayout.LayoutParams.WRAP_CONTENT, 1f);
        tml.leftMargin = dp(8);
        tMode.setLayoutParams(tml);
        rowMode.addView(tMode);
        setCard.addView(rowMode);

        LinearLayout rowSize = new LinearLayout(this);
        rowSize.setOrientation(LinearLayout.HORIZONTAL);
        rowSize.setGravity(Gravity.CENTER_VERTICAL);
        LinearLayout.LayoutParams rsl = new LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT, LinearLayout.LayoutParams.WRAP_CONTENT);
        rsl.bottomMargin = dp(8);
        rowSize.setLayoutParams(rsl);
        TextView lSize = makeText("单次测速大小", 13, C_TEXT2, false);
        lSize.setLayoutParams(new LinearLayout.LayoutParams(dp(94), LinearLayout.LayoutParams.WRAP_CONTENT));
        rowSize.addView(lSize);
        edSize = makeEdit(InputType.TYPE_CLASS_NUMBER, 76, false);
        rowSize.addView(edSize);
        btnUnit = makeButton("MB", C_CARD, 0xFFF1F5F9, C_BORDER, C_TEXT, 1);
        LinearLayout.LayoutParams spl2 = new LinearLayout.LayoutParams(dp(74), LinearLayout.LayoutParams.WRAP_CONTENT);
        spl2.leftMargin = dp(6);
        btnUnit.setLayoutParams(spl2);
        btnUnit.setPadding(dp(6), dp(8), dp(6), dp(8));
        rowSize.addView(btnUnit);
        TextView tSize = makeText("每个候选下载量（64KB–50MB）", 11, C_TEXT3, false);
        tSize.setGravity(Gravity.END);
        tSize.setSingleLine(true);
        tSize.setEllipsize(android.text.TextUtils.TruncateAt.END);
        LinearLayout.LayoutParams tsl = new LinearLayout.LayoutParams(0, LinearLayout.LayoutParams.WRAP_CONTENT, 1f);
        tsl.leftMargin = dp(8);
        tSize.setLayoutParams(tsl);
        rowSize.addView(tSize);
        setCard.addView(rowSize);

        LinearLayout rowUrl = new LinearLayout(this);
        rowUrl.setOrientation(LinearLayout.HORIZONTAL);
        rowUrl.setGravity(Gravity.CENTER_VERTICAL);
        LinearLayout.LayoutParams rul = new LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT, LinearLayout.LayoutParams.WRAP_CONTENT);
        rul.bottomMargin = dp(8);
        rowUrl.setLayoutParams(rul);
        TextView lUrl = makeText("测速地址", 13, C_TEXT2, false);
        lUrl.setLayoutParams(new LinearLayout.LayoutParams(dp(94), LinearLayout.LayoutParams.WRAP_CONTENT));
        rowUrl.addView(lUrl);
        edUrl = makeEdit(InputType.TYPE_CLASS_TEXT | InputType.TYPE_TEXT_VARIATION_URI, 0, true);
        rowUrl.addView(edUrl);
        setCard.addView(rowUrl);

        LinearLayout hintRow = new LinearLayout(this);
        hintRow.setOrientation(LinearLayout.HORIZONTAL);
        hintRow.setGravity(Gravity.CENTER_VERTICAL);
        hintRow.setLayoutParams(new LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT, LinearLayout.LayoutParams.WRAP_CONTENT));
        tvHint = makeText("", 11, C_TEXT2, false);
        tvHint.setLayoutParams(new LinearLayout.LayoutParams(0, LinearLayout.LayoutParams.WRAP_CONTENT, 1f));
        hintRow.addView(tvHint);
        btnSave = makeButton("保存设置", C_ACCENT_LIGHT, 0xFFDBEAFE, 0xFFBFD3FF, C_ACCENT_DARK, 1);
        LinearLayout.LayoutParams bsl = new LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.WRAP_CONTENT, LinearLayout.LayoutParams.WRAP_CONTENT);
        bsl.leftMargin = dp(8);
        btnSave.setLayoutParams(bsl);
        hintRow.addView(btnSave);
        setCard.addView(hintRow);
        root.addView(setCard);

        /* Node list card */
        LinearLayout listCard = makeCard();
        LinearLayout listHeader = new LinearLayout(this);
        listHeader.setOrientation(LinearLayout.HORIZONTAL);
        listHeader.setGravity(Gravity.CENTER_VERTICAL);
        LinearLayout.LayoutParams lhl = new LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT, LinearLayout.LayoutParams.WRAP_CONTENT);
        lhl.bottomMargin = dp(6);
        listHeader.setLayoutParams(lhl);
        TextView listTitle = makeText("节点测速", 16, C_TEXT, true);
        listTitle.setLayoutParams(new LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.WRAP_CONTENT, LinearLayout.LayoutParams.WRAP_CONTENT));
        listHeader.addView(listTitle);
        tvListInfo = makeText("", 11, C_TEXT2, false);
        tvListInfo.setGravity(Gravity.END);
        tvListInfo.setLayoutParams(new LinearLayout.LayoutParams(0, LinearLayout.LayoutParams.WRAP_CONTENT, 1f));
        listHeader.addView(tvListInfo);
        listCard.addView(listHeader);
        tvEmpty = makeText("正在等待连接 Clash…", 13, C_TEXT2, false);
        tvEmpty.setGravity(Gravity.CENTER);
        tvEmpty.setPadding(dp(8), dp(22), dp(8), dp(22));
        tvEmpty.setLayoutParams(new LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT, LinearLayout.LayoutParams.WRAP_CONTENT));
        listCard.addView(tvEmpty);
        nodeContainer = new LinearLayout(this);
        nodeContainer.setOrientation(LinearLayout.VERTICAL);
        nodeContainer.setLayoutParams(new LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT, LinearLayout.LayoutParams.WRAP_CONTENT));
        listCard.addView(nodeContainer);
        root.addView(listCard);

        setupListeners();
        return scroll;
    }

    private void setupListeners() {
        btnTest.setOnClickListener(new View.OnClickListener() {
            @Override
            public void onClick(View v) {
                if (EngineService.isRunning()) EngineService.sendAction(MainActivity.this, EngineService.ACTION_TEST);
                else EngineService.sendAction(MainActivity.this, EngineService.ACTION_START);
            }
        });
        btnPause.setOnClickListener(new View.OnClickListener() {
            @Override
            public void onClick(View v) {
                if (EngineService.isRunning()) EngineService.sendAction(MainActivity.this, EngineService.ACTION_PAUSE);
            }
        });
        btnService.setOnClickListener(new View.OnClickListener() {
            @Override
            public void onClick(View v) {
                if (EngineService.isRunning()) EngineService.sendAction(MainActivity.this, EngineService.ACTION_STOP);
                else EngineService.sendAction(MainActivity.this, EngineService.ACTION_START);
            }
        });
        btnSave.setOnClickListener(new View.OnClickListener() {
            @Override
            public void onClick(View v) {
                saveSettings();
            }
        });
        btnUnit.setOnClickListener(new View.OnClickListener() {
            @Override
            public void onClick(View v) {
                btnUnit.setText("MB".contentEquals(btnUnit.getText()) ? "KB" : "MB");
            }
        });
        btnMode.setOnClickListener(new View.OnClickListener() {
            @Override
            public void onClick(View v) {
                String cur = btnMode.getText().toString();
                if ("智能".contentEquals(cur)) btnMode.setText("仅延迟");
                else if ("仅延迟".contentEquals(cur)) btnMode.setText("带宽");
                else btnMode.setText("智能");
            }
        });
    }

    private static String modeLabelOf(int mode) {
        if (mode == Prefs.MODE_LATENCY) return "仅延迟";
        if (mode == Prefs.MODE_BANDWIDTH) return "带宽";
        return "智能";
    }

    private static int modeValueOf(String label) {
        if ("仅延迟".contentEquals(label)) return Prefs.MODE_LATENCY;
        if ("带宽".contentEquals(label)) return Prefs.MODE_BANDWIDTH;
        return Prefs.MODE_SMART;
    }

    private void loadPrefsToFields() {
        uiCfg = Prefs.load(this);
        edInterval.setText(String.valueOf(uiCfg.intervalSec));
        edCand.setText(String.valueOf(uiCfg.candidateCount));
        btnMode.setText(modeLabelOf(uiCfg.testMode));
        int kb = uiCfg.testSizeKb;
        if (kb >= 1024 && kb % 1024 == 0) {
            edSize.setText(String.valueOf(kb / 1024));
            btnUnit.setText("MB");
        } else {
            edSize.setText(String.valueOf(kb));
            btnUnit.setText("KB");
        }
        edUrl.setText(uiCfg.testUrl);
    }

    private void updateSettingsHint() {
        String sizeStr = formatSizeKb(uiCfg.testSizeKb);
        if (uiCfg.testMode == Prefs.MODE_LATENCY) {
            tvHint.setText(String.format(Locale.ROOT, "每 %d 秒一轮 · 仅延迟模式：不切换节点测带宽，不影响正常上网 · 保存后生效",
                    uiCfg.intervalSec));
        } else if (uiCfg.testMode == Prefs.MODE_BANDWIDTH) {
            tvHint.setText(String.format(Locale.ROOT, "每 %d 秒一轮 · 带宽模式：逐个切换节点测延迟前 %d 个%s，测速时其他应用可能短暂断网",
                    uiCfg.intervalSec, uiCfg.candidateCount, uiCfg.includeCurrent ? "（含当前）" : ""));
        } else {
            tvHint.setText(String.format(Locale.ROOT, "每 %d 秒一轮 · 智能模式：平时只对延迟前 2 个候选实测带宽%s（约 2–3 秒），息屏且充电时测前 %d 个 · 每个 %s · 保存后生效",
                    uiCfg.intervalSec, uiCfg.includeCurrent ? "（含当前）" : "", uiCfg.candidateCount, sizeStr));
        }
    }

    private void saveSettings() {
        int interval;
        int candidates;
        int sizeVal;
        try {
            interval = Integer.parseInt(edInterval.getText().toString().trim());
        } catch (Exception e) {
            interval = 0;
        }
        if (interval < 5 || interval > 86400) {
            Toast.makeText(this, "测速间隔请输入 5–86400 之间的整数（秒）", Toast.LENGTH_LONG).show();
            edInterval.requestFocus();
            return;
        }
        try {
            candidates = Integer.parseInt(edCand.getText().toString().trim());
        } catch (Exception e) {
            candidates = 0;
        }
        if (candidates < 1 || candidates > 512) {
            Toast.makeText(this, "候选数请输入 1–512 之间的整数", Toast.LENGTH_LONG).show();
            edCand.requestFocus();
            return;
        }
        try {
            sizeVal = Integer.parseInt(edSize.getText().toString().trim());
        } catch (Exception e) {
            sizeVal = 0;
        }
        int unit = "MB".contentEquals(btnUnit.getText()) ? 1 : 0;
        int sizeKb = unit == 1 ? sizeVal * 1024 : sizeVal;
        if (sizeVal <= 0 || sizeKb < 64 || sizeKb > 51200) {
            Toast.makeText(this, "单次测速大小请输入 64 KB – 51200 KB（50 MB）之间的整数", Toast.LENGTH_LONG).show();
            edSize.requestFocus();
            return;
        }
        String url = edUrl.getText().toString().trim();
        if (!(url.startsWith("http://") || url.startsWith("https://")) || url.length() < 12) {
            Toast.makeText(this, "测速地址需要以 http:// 或 https:// 开头", Toast.LENGTH_LONG).show();
            edUrl.requestFocus();
            return;
        }
        Prefs.Config cfg = Prefs.load(this);
        cfg.intervalSec = interval;
        cfg.candidateCount = candidates;
        cfg.testSizeKb = sizeKb;
        cfg.testUrl = url;
        cfg.testMode = modeValueOf(btnMode.getText().toString());
        Prefs.save(this, cfg);
        uiCfg = cfg;
        updateSettingsHint();
        if (EngineService.isRunning()) EngineService.sendAction(this, EngineService.ACTION_CONFIG);
        InputMethodManager imm = (InputMethodManager) getSystemService(Context.INPUT_METHOD_SERVICE);
        if (imm != null) imm.hideSoftInputFromWindow(edUrl.getWindowToken(), 0);
        Toast.makeText(this, "设置已保存并立即生效", Toast.LENGTH_SHORT).show();
    }

    private static String formatSizeKb(int kb) {
        if (kb >= 1024 && kb % 1024 == 0) return (kb / 1024) + " MB";
        if (kb >= 1024) return String.format(Locale.ROOT, "%.1f MB", kb / 1024.0);
        return kb + " KB";
    }

    private static String fmtSpeed(double mbps) {
        if (mbps >= 100.0) return String.format(Locale.ROOT, "%.1f Mbps", mbps);
        return String.format(Locale.ROOT, "%.2f Mbps", mbps);
    }

    private static String modeName(String mode) {
        if ("global".equalsIgnoreCase(mode)) return "全局模式";
        if ("direct".equalsIgnoreCase(mode)) return "直连模式";
        return "规则模式";
    }

    private void setBadge(String text, int bgColor, int textColor) {
        String key = text + "|" + bgColor + "|" + textColor;
        if (key.equals(lastBadgeKey)) return;
        lastBadgeKey = key;
        badge.setText(text);
        badge.setTextColor(textColor);
        badge.setBackground(rounded(bgColor, 14, 0, 0));
        badge.setPadding(dp(10), dp(5), dp(10), dp(5));
    }

    private void refreshUi() {
        boolean running = EngineService.isRunning();
        AppState.Snapshot s = AppState.I.snapshot();
        long now = System.currentTimeMillis();

        if (!running) {
            setBadge("● 已停止", 0xFFF1F5F9, C_TEXT2);
        } else if (!s.connected) {
            setBadge("● 未连接 Clash", C_RED_BG, C_RED);
        } else if (s.paused) {
            setBadge("● 已暂停自动测速", C_AMBER_BG, C_AMBER);
        } else {
            setBadge("● 已连接 Clash", C_GREEN_BG, C_GREEN_DARK);
        }

        String nodeText = (s.current != null && !s.current.isEmpty()) ? s.current : "—";
        if (!nodeText.equals(tvNode.getText().toString())) tvNode.setText(nodeText);
        String speedText;
        int speedColor = C_TEXT2;
        if (s.currentSpeed > 0.0) {
            speedText = "实测带宽：" + fmtSpeed(s.currentSpeed);
            speedColor = C_GREEN_DARK;
        } else if (running && s.roundActive) {
            speedText = "正在测速，请稍候…";
        } else if (running && s.connected && s.roundLatencyOnly && s.currentLatencyMs > 0
                && s.current != null && !s.current.isEmpty()) {
            speedText = "延迟：" + s.currentLatencyMs + " ms（仅延迟模式，未测带宽）";
            speedColor = C_GREEN_DARK;
        } else if (running && s.connected && s.current != null && !s.current.isEmpty()) {
            speedText = "等待下一轮测速";
        } else if (!running) {
            speedText = "服务未运行";
        } else {
            speedText = "—";
        }
        if (!speedText.equals(tvSpeed.getText().toString())) tvSpeed.setText(speedText);
        tvSpeed.setTextColor(speedColor);

        String groupText = (s.group != null && !s.group.isEmpty()) ? s.group : "—";
        if (!groupText.equals(tvGroup.getText().toString())) tvGroup.setText(groupText);
        String modeText;
        if (!running) modeText = "服务未运行";
        else if (!s.connected) modeText = "等待连接 Clash";
        else if (s.group == null || s.group.isEmpty()) modeText = "正在识别策略组…";
        else modeText = modeName(s.mode) + " · 混合端口 " + s.proxyPort + (s.paused ? " · 已暂停" : "");
        if (!modeText.equals(tvMode.getText().toString())) tvMode.setText(modeText);

        String cdText;
        int cdColor = C_TEXT;
        if (!running) {
            cdText = "已停止";
            cdColor = C_TEXT2;
        } else if (!s.connected) {
            cdText = "--:--";
        } else if (s.roundActive) {
            cdText = "测速中";
            cdColor = C_ACCENT;
        } else if (s.paused) {
            cdText = "已暂停";
            cdColor = C_AMBER;
        } else if (s.nextRoundAt > now) {
            long rem = (s.nextRoundAt - now + 999L) / 1000L;
            cdText = String.format(Locale.ROOT, "%02d:%02d", rem / 60, rem % 60);
        } else {
            cdText = "00:00";
        }
        if (!cdText.equals(tvCountdown.getText().toString())) tvCountdown.setText(cdText);
        tvCountdown.setTextColor(cdColor);

        String subText;
        if (!running) {
            subText = "点击「开始自动测速」启动";
        } else if (!s.connected) {
            subText = "连接后自动开始";
        } else if (s.roundActive) {
            if (s.testedCount > 0) subText = "第 " + s.roundSeq + " 轮 · " + s.doneCount + "/" + s.testedCount;
            else subText = "第 " + s.roundSeq + " 轮 · 延迟预检";
        } else if (s.paused) {
            subText = "点击「继续」恢复";
        } else {
            subText = "每 " + uiCfg.intervalSec + " 秒 · " + modeLabelOf(uiCfg.testMode) + "模式 · 候选 " + uiCfg.candidateCount
                    + " · " + formatSizeKb(uiCfg.testSizeKb);
        }
        if (!subText.equals(tvSub.getText().toString())) tvSub.setText(subText);

        String phaseText = (s.phaseText != null && !s.phaseText.isEmpty()) ? s.phaseText : "准备就绪";
        if (!phaseText.equals(tvPhase.getText().toString())) tvPhase.setText(phaseText);
        if (running && s.roundActive && s.testedCount > 0) {
            if (progress.getVisibility() != View.VISIBLE) progress.setVisibility(View.VISIBLE);
            progress.setMax(s.testedCount);
            progress.setProgress(Math.min(s.doneCount, s.testedCount));
        } else if (progress.getVisibility() != View.GONE) {
            progress.setVisibility(View.GONE);
        }

        int runningI = running ? 1 : 0;
        boolean runningChanged = runningI != lastRunning;
        if (runningChanged) {
            lastRunning = runningI;
            btnService.setText(running ? "停止服务" : "开始自动测速");
            if (running) {
                styleButton(btnService, C_CARD, 0xFFF1F5F9, C_BORDER, C_BTN_TEXT, 1);
            } else {
                styleButton(btnService, C_ACCENT, C_ACCENT_DARK, C_ACCENT, Color.WHITE, 0);
            }
            btnPause.setEnabled(running);
            btnPause.setAlpha(running ? 1f : 0.5f);
        }
        int roundI = s.roundActive ? 1 : 0;
        if (roundI != lastRoundActive || runningChanged) {
            lastRoundActive = roundI;
            boolean canTest = running && !s.roundActive;
            btnTest.setEnabled(canTest);
            btnTest.setAlpha(canTest ? 1f : 0.55f);
            btnTest.setText(s.roundActive ? "正在测速…" : "立即测速并切换");
        }
        int pausedI = s.paused ? 1 : 0;
        if (pausedI != lastPaused || runningChanged) {
            lastPaused = pausedI;
            btnPause.setText(s.paused ? "继续自动测速" : "暂停自动测速");
            if (s.paused && running) {
                styleButton(btnPause, C_ACCENT_LIGHT, 0xFFDBEAFE, 0xFFBFD3FF, C_ACCENT_DARK, 1);
            } else {
                styleButton(btnPause, C_CARD, 0xFFF1F5F9, C_BORDER, C_BTN_TEXT, 1);
            }
        }
        int connectedI = s.connected ? 1 : 0;
        if (connectedI != lastConnected) {
            lastConnected = connectedI;
        }

        String info;
        String sizeStr = formatSizeKb(uiCfg.testSizeKb);
        if (s.roundLatencyOnly) {
            info = s.nodeCount > 0 ? ("共 " + s.nodeCount + " 个 · 仅延迟模式（不测带宽）") : "仅延迟模式（不测带宽）";
        } else if (s.nodeCount > 0) {
            if (s.testedCount > 0) {
                info = "共 " + s.nodeCount + " 个 · 本轮测速 " + s.testedCount + " 个 · 每个 " + sizeStr;
            } else {
                info = "共 " + s.nodeCount + " 个 · 延迟前 " + uiCfg.candidateCount + " 个测带宽 · 每个 " + sizeStr;
            }
        } else {
            info = "延迟前 " + uiCfg.candidateCount + " 个测带宽 · 每个 " + sizeStr;
        }
        if (!info.equals(lastListInfo)) {
            lastListInfo = info;
            tvListInfo.setText(info);
        }

        if (s.uiVersion != lastUiVersion) {
            lastUiVersion = s.uiVersion;
            rebuildList(s, running);
        }
    }

    private void rebuildList(AppState.Snapshot s, boolean running) {
        nodeContainer.removeAllViews();
        List<AppState.NodeResult> nodes = s.nodes;
        if (nodes == null || nodes.isEmpty()) {
            tvEmpty.setVisibility(View.VISIBLE);
            String msg;
            if (!running) msg = "服务未运行，点击「开始自动测速」";
            else if (!s.connected) msg = "正在等待连接 Clash…";
            else if (s.roundActive) msg = "正在识别节点并测速，请稍候…";
            else msg = "暂无测速结果，点击「立即测速并切换」开始";
            tvEmpty.setText(msg);
            return;
        }
        tvEmpty.setVisibility(View.GONE);
        for (int i = 0; i < nodes.size(); i++) {
            AppState.NodeResult r = nodes.get(i);
            boolean isFast = r.status == AppState.NODE_FASTEST;
            boolean isCur = s.current != null && s.current.equals(r.name);

            int bgColor = C_CARD;
            if (isFast) bgColor = C_GREEN_BG;
            else if (isCur && r.status != AppState.NODE_FAILED && r.status != AppState.NODE_SKIPPED) bgColor = C_ACCENT_LIGHT;

            LinearLayout row = new LinearLayout(this);
            row.setOrientation(LinearLayout.HORIZONTAL);
            row.setGravity(Gravity.CENTER_VERTICAL);
            row.setPadding(dp(8), dp(7), dp(8), dp(7));
            row.setBackground(rounded(bgColor, 8, 0, 0));
            LinearLayout.LayoutParams rlp = new LinearLayout.LayoutParams(
                    LinearLayout.LayoutParams.MATCH_PARENT, LinearLayout.LayoutParams.WRAP_CONTENT);
            rlp.bottomMargin = dp(3);
            nodeContainer.addView(row, rlp);

            int nameColor = C_TEXT;
            boolean nameBold = false;
            if (isFast) {
                nameColor = C_GREEN_DARK;
                nameBold = true;
            } else if (isCur && r.status != AppState.NODE_SKIPPED && r.status != AppState.NODE_FAILED) {
                nameColor = C_ACCENT_DARK;
                nameBold = true;
            } else if (r.status == AppState.NODE_SKIPPED || r.status == AppState.NODE_FAILED) {
                nameColor = C_TEXT2;
            }
            addCell(row, String.valueOf(i + 1), 24, 0, 11, isFast ? C_GREEN_DARK : C_TEXT2, isFast, Gravity.START);
            addCell(row, r.name, 0, 1f, 12.5f, nameColor, nameBold, Gravity.START);
            addCell(row, r.latencyMs > 0 ? (r.latencyMs + " ms") : "—", 50, 0, 11, r.latencyMs > 0 ? C_TEXT2 : C_TEXT3, false, Gravity.END);
            String spd = r.speedMbps > 0.0 ? fmtSpeed(r.speedMbps) : "—";
            int spdColor = r.speedMbps > 0.0 ? (isFast ? C_GREEN_DARK : C_TEXT) : C_TEXT3;
            addCell(row, spd, 78, 0, 11, spdColor, isFast, Gravity.END);

            String st;
            int stColor = C_TEXT2;
            boolean stBold = false;
            switch (r.status) {
                case AppState.NODE_FASTEST:
                    st = "★ 已切换";
                    stColor = C_GREEN_DARK;
                    stBold = true;
                    break;
                case AppState.NODE_OK:
                    if (r.speedMbps <= 0 && r.note != null && !r.note.isEmpty()
                            && !"完成".equals(r.note)) {
                        st = r.note;
                        stColor = C_GREEN_DARK;
                        stBold = true;
                    } else if (isCur) {
                        st = "● 当前";
                        stColor = C_ACCENT_DARK;
                        stBold = true;
                    } else {
                        st = "可用";
                        stColor = C_GREEN_DARK;
                    }
                    break;
                case AppState.NODE_TESTING:
                    st = "测速中…";
                    stColor = C_ACCENT;
                    break;
                case AppState.NODE_QUEUED:
                    st = "待测速";
                    break;
                case AppState.NODE_PENDING:
                    st = "等待中";
                    break;
                case AppState.NODE_SKIPPED:
                    st = (r.note == null || r.note.isEmpty()) ? "候选外" : r.note;
                    stColor = C_TEXT3;
                    break;
                case AppState.NODE_FAILED:
                    st = (r.note == null || r.note.isEmpty()) ? "不可用" : r.note;
                    stColor = C_AMBER;
                    break;
                default:
                    st = "—";
                    stColor = C_TEXT3;
            }
            addCell(row, st, 62, 0, 11, stColor, stBold, Gravity.END);
        }
    }

    private void addCell(LinearLayout row, String text, int widthDp, float weight, float sp, int color,
                         boolean bold, int gravity) {
        TextView tv = makeText(text, sp, color, bold);
        tv.setSingleLine(true);
        tv.setEllipsize(android.text.TextUtils.TruncateAt.END);
        tv.setGravity(gravity | Gravity.CENTER_VERTICAL);
        LinearLayout.LayoutParams lp;
        if (weight > 0) lp = new LinearLayout.LayoutParams(0, LinearLayout.LayoutParams.WRAP_CONTENT, weight);
        else lp = new LinearLayout.LayoutParams(dp(widthDp), LinearLayout.LayoutParams.WRAP_CONTENT);
        if (widthDp > 0 && weight == 0) lp.leftMargin = dp(2);
        tv.setLayoutParams(lp);
        row.addView(tv);
    }
}
