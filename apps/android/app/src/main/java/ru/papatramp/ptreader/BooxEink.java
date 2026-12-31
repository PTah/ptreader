package ru.papatramp.ptreader;

import android.app.Activity;
import android.content.Context;
import android.content.Intent;
import android.net.Uri;
import android.os.Build;
import android.os.Handler;
import android.os.Looper;
import android.provider.Settings;
import android.util.Log;
import android.view.View;
import android.view.Window;
import android.view.WindowManager;

import java.io.BufferedReader;
import java.io.File;
import java.io.FileReader;
import java.io.FileWriter;
import java.lang.reflect.Method;

import org.lsposed.hiddenapibypass.HiddenApiBypass;

/**
 * Управление e-ink экраном и подсветкой BOOX через классы прошивки.
 *
 * На Android 11 DeviceController закрыт hidden API: без обхода reflection
 * жесты яркости и теплоты ничего не меняют. Нужен и WRITE_SETTINGS.
 */
final class BooxEink {

    private static final String TAG = "ptreader";
    private static final int LIGHT_TYPE_FL = 1;
    private static final int LIGHT_TYPE_WARM = 2;
    private static final int LIGHT_TYPE_COLD = 3;
    private static final int LIGHT_TYPE_CTM_TEMP = 6;
    private static final int LIGHT_TYPE_CTM_BRIGHT = 7;
    private static final int WARM_INDEX = 2;
    private static final int DEFAULT_STEP = 2;

    private static Boolean available;
    private static Boolean ctm;
    private static boolean hiddenTried;
    private static boolean askedWriteSettings;
    private static int pageTurns;
    private static String lastError = "";
    private static final Handler MAIN = new Handler(Looper.getMainLooper());
    private static final Runnable QUIET_REFRESH = new Runnable() {
        @Override
        public void run() {
            if (scrollView != null) {
                quietRefresh(scrollView);
            }
        }
    };
    private static View scrollView;
    private static View pageView;
    private static final Runnable PAGE_GC = new Runnable() {
        @Override
        public void run() {
            if (pageView != null) {
                refresh(pageView, true);
            }
        }
    };

    private BooxEink() {
    }

    static boolean available() {
        if (available == null) {
            relaxHiddenApi();
            available = classExists("com.onyx.android.sdk.api.device.epd.EpdController")
                    || classExists("com.onyx.android.sdk.device.EpdController")
                    || classExists("android.onyx.hardware.DeviceController")
                    || classExists("com.onyx.android.sdk.device.Device");
        }
        return available;
    }

    static String lastError() {
        return lastError;
    }

    static void prepare(Activity activity) {
        if (activity == null) {
            return;
        }
        available();
        View root = activity.getWindow() != null ? activity.getWindow().getDecorView() : null;
        if (root != null) {
            setDefaultMode(root, "GU");
        }
    }

    /**
     * Список книг: частичное обновление без полного GC.
     * Полный refresh на e-ink сначала заливает экран белым, и на тёмной
     * теме это видно как белая вспышка при каждой промотке.
     */
    static void prepareScroll(View view, int background) {
        if (view == null) {
            return;
        }
        view.setBackgroundColor(background);
        view.setOverScrollMode(View.OVER_SCROLL_NEVER);
        view.setVerticalFadingEdgeEnabled(false);
        view.setHorizontalFadingEdgeEnabled(false);
        setDefaultMode(view, "DU");
        view.setOnScrollChangeListener(new View.OnScrollChangeListener() {
            @Override
            public void onScrollChange(View v, int scrollX, int scrollY,
                    int oldScrollX, int oldScrollY) {
                scrollView = v;
                setDefaultMode(v, "DU");
                MAIN.removeCallbacks(QUIET_REFRESH);
                MAIN.postDelayed(QUIET_REFRESH, 280);
            }
        });
    }

    static void quietRefresh(View view) {
        if (view == null || !available()) {
            return;
        }
        invokeEpd("invalidate", view, "GU");
        invokeViewMode(view, false);
    }

    static void afterPageTurn(View view) {
        pageTurns++;
        pageView = view;
        quietRefresh(view);
        // Полный GC на каждом листании держит UI, пока e-ink перерисовывает
        // весь экран. Делаем его после паузы, а не внутри жеста.
        if (pageTurns % 8 == 0) {
            MAIN.removeCallbacks(PAGE_GC);
            MAIN.postDelayed(PAGE_GC, 450);
        }
    }

    static void refresh(View view, boolean full) {
        if (view == null || !available()) {
            return;
        }
        invokeEpd("invalidate", view, full ? "GC" : "GU");
        invokeViewMode(view, full);
        if (full) {
            view.invalidate();
        }
    }

    static boolean hasWarmth(Context ctx) {
        if (!available()) {
            return false;
        }
        Object has = callDevice("hasCTMBrightness", ctx);
        if (has instanceof Boolean) {
            return (Boolean) has;
        }
        return isCtm() || callDevice("setWarmLightDeviceValue", ctx, 0) != Miss.VALUE
                || getLightValue(LIGHT_TYPE_WARM) != null
                || getLightValue(LIGHT_TYPE_CTM_TEMP) != null;
    }

    static int brightness(Context ctx) {
        Integer v = firstInt(
                getLightValue(brightnessType()),
                getLightValue(LIGHT_TYPE_COLD),
                getLightValue(LIGHT_TYPE_FL),
                deviceInt("getFrontLightValue", ctx),
                deviceInt("getBrightnessConfig", ctx, 3),
                systemInt(ctx, "screen_ctm_brightness"),
                systemInt(ctx, "screen_cold_brightness"),
                sysfsInt("/sys/class/backlight/white/brightness"),
                callFrontLight("getBrightness", ctx));
        if (v != null) {
            return v;
        }
        Window window = ctx instanceof Activity ? ((Activity) ctx).getWindow() : null;
        if (window != null) {
            float current = window.getAttributes().screenBrightness;
            if (current >= 0f) {
                return Math.round(current * 255f);
            }
        }
        return 0;
    }

    static int warmth(Context ctx) {
        Integer v = firstInt(
                getLightValue(warmthType()),
                getLightValue(LIGHT_TYPE_WARM),
                deviceInt("getBrightnessConfig", ctx, WARM_INDEX),
                systemInt(ctx, "screen_ctm_temperature"),
                systemInt(ctx, "screen_warm_brightness"),
                sysfsInt("/sys/class/backlight/warm/brightness"),
                callDevice("getWarmLightConfigValue", ctx),
                callFrontLight("getWarmLightConfigValue", ctx));
        return v == null ? 0 : v;
    }

    static int maxBrightness(Context ctx) {
        Integer v = firstInt(
                getMaxLightValue(brightnessType()),
                getMaxLightValue(LIGHT_TYPE_COLD),
                getMaxLightValue(LIGHT_TYPE_FL),
                sysfsInt("/sys/class/backlight/white/max_brightness"),
                callDevice("getMaxLightValue", ctx));
        if (v != null && v > 0) {
            return v;
        }
        int current = brightness(ctx);
        return current > 32 ? 255 : (available() ? 255 : 255);
    }

    static int maxWarmth(Context ctx) {
        Integer v = firstInt(
                getMaxLightValue(warmthType()),
                getMaxLightValue(LIGHT_TYPE_WARM),
                sysfsInt("/sys/class/backlight/warm/max_brightness"));
        if (v != null && v > 0) {
            return v;
        }
        return maxBrightness(ctx);
    }

    static boolean setBrightness(Context ctx, int value) {
        lastError = "";
        int max = Math.max(1, maxBrightness(ctx));
        int clamped = Math.max(0, Math.min(max, value));
        int previous = brightness(ctx);
        int warm = warmth(ctx);
        openFrontLight(ctx);
        boolean applied = setLightValue(brightnessType(), clamped)
                || setLightValue(LIGHT_TYPE_COLD, clamped)
                || setLightValue(LIGHT_TYPE_FL, clamped)
                || deviceCall("setColdLightDeviceValue", ctx, clamped)
                || deviceCall("setFrontLightValue", ctx, clamped)
                || deviceCall("setFrontLightConfigValue", ctx, clamped)
                || callFrontLight("setBrightness", ctx, clamped) != Miss.VALUE;
        if (applied && previous > 0 && warm > 0) {
            int scaledWarm = Math.max(0, Math.min(maxWarmth(ctx),
                    Math.round(warm * (clamped / (float) previous))));
            deviceCall("setWarmLightDeviceValue", ctx, scaledWarm);
            setLightValue(LIGHT_TYPE_WARM, scaledWarm);
        }
        applied = applied
                || putSystem(ctx, "screen_ctm_brightness", clamped)
                || putSystem(ctx, "screen_cold_brightness", clamped)
                || writeSysfs("/sys/class/backlight/white/brightness", clamped);
        if (applied) {
            putSystem(ctx, "cold_brightness_state_key", clamped > 0 ? 1 : 0);
            putSystem(ctx, "ctm_brightness_state_key", clamped > 0 ? 1 : 0);
        }
        if (!applied && ctx instanceof Activity && !available()) {
            Window window = ((Activity) ctx).getWindow();
            WindowManager.LayoutParams lp = window.getAttributes();
            lp.screenBrightness = clamped / (float) max;
            window.setAttributes(lp);
            applied = true;
        }
        if (!applied) {
            lastError = lightError(ctx, "не удалось изменить яркость BOOX");
            ensureWriteSettings(ctx);
        }
        Log.i(TAG, "brightness=" + clamped + "/" + max + " applied=" + applied);
        return applied;
    }

    static boolean setWarmth(Context ctx, int value) {
        lastError = "";
        int max = Math.max(1, maxWarmth(ctx));
        int clamped = Math.max(0, Math.min(max, value));
        openFrontLight(ctx);
        boolean applied = setLightValue(warmthType(), clamped)
                || setLightValue(LIGHT_TYPE_WARM, clamped)
                || deviceCall("setWarmLightDeviceValue", ctx, clamped)
                || callDevice("setWarmLightConfigValue", ctx, clamped) != Miss.VALUE
                || callFrontLight("setWarmLightDeviceValue", ctx, clamped) != Miss.VALUE
                || putSystem(ctx, "screen_ctm_temperature", clamped)
                || putSystem(ctx, "screen_warm_brightness", clamped)
                || writeSysfs("/sys/class/backlight/warm/brightness", clamped);
        if (applied) {
            putSystem(ctx, "warm_brightness_state_key", clamped > 0 ? 1 : 0);
            putSystem(ctx, "ctm_temperature_state_key", clamped > 0 ? 1 : 0);
        }
        if (!applied) {
            lastError = lightError(ctx, "не удалось изменить теплоту BOOX");
            ensureWriteSettings(ctx);
        }
        Log.i(TAG, "warmth=" + clamped + "/" + max + " applied=" + applied);
        return applied;
    }

    static int adjustBrightness(Context ctx, int direction) {
        int step = Math.max(1, maxBrightness(ctx) / 16);
        if (step < 1) {
            step = DEFAULT_STEP;
        }
        int next = brightness(ctx) + direction * step;
        setBrightness(ctx, next);
        return brightness(ctx);
    }

    static int adjustWarmth(Context ctx, int direction) {
        int step = Math.max(1, maxWarmth(ctx) / 16);
        int next = warmth(ctx) + direction * step;
        setWarmth(ctx, next);
        return warmth(ctx);
    }

    private enum Miss { VALUE }

    private static boolean isCtm() {
        if (ctm == null) {
            Object value = invokeStatic("android.onyx.hardware.DeviceController", "checkCTM");
            ctm = value instanceof Boolean && (Boolean) value;
        }
        return ctm;
    }

    private static int brightnessType() {
        return isCtm() ? LIGHT_TYPE_CTM_BRIGHT : LIGHT_TYPE_COLD;
    }

    private static int warmthType() {
        return isCtm() ? LIGHT_TYPE_CTM_TEMP : LIGHT_TYPE_WARM;
    }

    private static Integer getLightValue(int type) {
        Object hidden = invokeHidden("android.onyx.hardware.DeviceController",
                "getLightValue", new Class<?>[] { Integer.TYPE }, type);
        if (hidden instanceof Integer) {
            return (Integer) hidden;
        }
        return asInt(invokeFlexible("android.onyx.hardware.DeviceController", "getLightValue", type));
    }

    private static Integer getMaxLightValue(int type) {
        Object hidden = invokeHidden("android.onyx.hardware.DeviceController",
                "getMaxLightValue", new Class<?>[] { Integer.TYPE }, type);
        if (hidden instanceof Integer) {
            return (Integer) hidden;
        }
        return asInt(invokeFlexible("android.onyx.hardware.DeviceController", "getMaxLightValue", type));
    }

    private static boolean setLightValue(int type, int value) {
        return invokeHidden("android.onyx.hardware.DeviceController", "setLightValue",
                new Class<?>[] { Integer.TYPE, Integer.TYPE, Integer.TYPE }, type, value, 0) != Miss.VALUE
                || invokeHidden("android.onyx.hardware.DeviceController", "setLightValue",
                new Class<?>[] { Integer.TYPE, Integer.TYPE }, type, value) != Miss.VALUE
                || invokeFlexible("android.onyx.hardware.DeviceController", "setLightValue", type, value)
                != Miss.VALUE
                || invokeFlexible("android.onyx.hardware.DeviceController",
                "setLightValue", type, value, 0) != Miss.VALUE;
    }

    private static void openFrontLight(Context ctx) {
        deviceCall("openFrontLight", ctx);
        invokeHidden("android.onyx.hardware.DeviceController", "openFrontLight",
                new Class<?>[] { Integer.TYPE }, 0);
        callDevice("openFrontLight", ctx);
        invokeFlexible("android.onyx.hardware.DeviceController", "openFrontLight", 0);
    }

    private static boolean deviceCall(String method, Context ctx, int value) {
        return invokeHidden("android.onyx.hardware.DeviceController", method,
                new Class<?>[] { Context.class, Integer.TYPE }, ctx, value) != Miss.VALUE
                || callDevice(method, ctx, value) != Miss.VALUE;
    }

    private static boolean deviceCall(String method, Context ctx) {
        return invokeHidden("android.onyx.hardware.DeviceController", method,
                new Class<?>[] { Context.class }, ctx) != Miss.VALUE
                || callDevice(method, ctx) != Miss.VALUE;
    }

    private static Integer deviceInt(String method, Context ctx) {
        Object hidden = invokeHidden("android.onyx.hardware.DeviceController", method,
                new Class<?>[] { Context.class }, ctx);
        if (hidden instanceof Integer) {
            return (Integer) hidden;
        }
        return asInt(callDevice(method, ctx));
    }

    private static Integer deviceInt(String method, Context ctx, int index) {
        Object hidden = invokeHidden("android.onyx.hardware.DeviceController", method,
                new Class<?>[] { Context.class, Integer.TYPE }, ctx, index);
        if (hidden instanceof Integer) {
            return (Integer) hidden;
        }
        return asInt(callDevice(method, ctx, index));
    }

    private static Object invokeHidden(String className, String method, Class<?>[] types, Object... args) {
        relaxHiddenApi();
        try {
            Class<?> cls = Class.forName(className);
            Method target = hiddenMethod(cls, method, types);
            if (target == null) {
                return Miss.VALUE;
            }
            Object value = target.invoke(null, args);
            if (value instanceof Boolean && !((Boolean) value)) {
                return Miss.VALUE;
            }
            return value == null ? Boolean.TRUE : value;
        } catch (Throwable t) {
            Log.w(TAG, className + "." + method + " hidden call failed: " + t.getMessage());
            return Miss.VALUE;
        }
    }

    private static Method hiddenMethod(Class<?> cls, String name, Class<?>... types) {
        try {
            Method getDeclaredMethod = Class.class.getDeclaredMethod(
                    "getDeclaredMethod", String.class, Class[].class);
            Method method = (Method) getDeclaredMethod.invoke(cls, name, types);
            if (method != null) {
                method.setAccessible(true);
                return method;
            }
        } catch (Throwable ignored) {
            // hidden API или другой набор аргументов
        }
        return findMethod(cls, name, types);
    }

    private static String lightError(Context ctx, String fallback) {
        if (ctx != null && Build.VERSION.SDK_INT >= 23) {
            try {
                if (!Settings.System.canWrite(ctx)) {
                    return "разрешите приложению изменять системные настройки";
                }
            } catch (Throwable ignored) {
                // оставляем исходный текст
            }
        }
        return fallback;
    }

    private static Integer systemInt(Context ctx, String key) {
        if (ctx == null) {
            return null;
        }
        try {
            return Settings.System.getInt(ctx.getContentResolver(), key);
        } catch (Throwable t) {
            return null;
        }
    }

    private static boolean putSystem(Context ctx, String key, int value) {
        if (ctx == null) {
            return false;
        }
        try {
            if (Build.VERSION.SDK_INT >= 23 && !Settings.System.canWrite(ctx)) {
                return false;
            }
            boolean ok = Settings.System.putInt(ctx.getContentResolver(), key, value);
            if (ok) {
                ctx.getContentResolver().notifyChange(Settings.System.getUriFor(key), null);
            }
            return ok;
        } catch (Throwable t) {
            return false;
        }
    }

    private static Integer sysfsInt(String path) {
        File file = new File(path);
        if (!file.isFile()) {
            return null;
        }
        try (BufferedReader reader = new BufferedReader(new FileReader(file))) {
            String line = reader.readLine();
            if (line == null) {
                return null;
            }
            return Integer.parseInt(line.trim());
        } catch (Throwable t) {
            return null;
        }
    }

    private static boolean writeSysfs(String path, int value) {
        File file = new File(path);
        if (!file.isFile()) {
            return false;
        }
        try (FileWriter writer = new FileWriter(file, false)) {
            writer.write(Integer.toString(value));
            writer.flush();
            return true;
        } catch (Throwable t) {
            return false;
        }
    }

    private static void ensureWriteSettings(Context ctx) {
        if (askedWriteSettings || ctx == null || Build.VERSION.SDK_INT < 23) {
            return;
        }
        try {
            if (Settings.System.canWrite(ctx)) {
                return;
            }
        } catch (Throwable ignored) {
            return;
        }
        askedWriteSettings = true;
        try {
            Intent intent = new Intent(Settings.ACTION_MANAGE_WRITE_SETTINGS);
            intent.setData(Uri.parse("package:" + ctx.getPackageName()));
            intent.addFlags(Intent.FLAG_ACTIVITY_NEW_TASK);
            ctx.startActivity(intent);
        } catch (Throwable t) {
            Log.w(TAG, "WRITE_SETTINGS request failed", t);
        }
    }

    static boolean canWriteSettings(Context ctx) {
        if (ctx == null || Build.VERSION.SDK_INT < 23) {
            return true;
        }
        try {
            return Settings.System.canWrite(ctx);
        } catch (Throwable t) {
            return false;
        }
    }

    static void requestWriteSettings(Context ctx) {
        askedWriteSettings = false;
        ensureWriteSettings(ctx);
    }

    private static void relaxHiddenApi() {
        if (hiddenTried) {
            return;
        }
        hiddenTried = true;
        if (Build.VERSION.SDK_INT >= 28) {
            try {
                boolean ok = HiddenApiBypass.addHiddenApiExemptions("L");
                Log.i(TAG, "hidden API bypass=" + ok);
                if (ok) {
                    return;
                }
            } catch (Throwable t) {
                Log.w(TAG, "hidden API bypass failed", t);
            }
        }
        try {
            Method forName = Class.class.getDeclaredMethod("forName", String.class);
            Method getDeclaredMethod = Class.class.getDeclaredMethod(
                    "getDeclaredMethod", String.class, Class[].class);
            Class<?> runtimeClass = (Class<?>) forName.invoke(null, "dalvik.system.VMRuntime");
            Method getRuntime = (Method) getDeclaredMethod.invoke(
                    runtimeClass, "getRuntime", new Class<?>[0]);
            Object runtime = getRuntime.invoke(null);
            Method setExemptions = (Method) getDeclaredMethod.invoke(
                    runtimeClass, "setHiddenApiExemptions", new Class[] { String[].class });
            setExemptions.invoke(runtime, new Object[] { new String[] { "L" } });
        } catch (Throwable t) {
            try {
                Class<?> runtimeClass = Class.forName("dalvik.system.VMRuntime");
                Method getRuntime = runtimeClass.getDeclaredMethod("getRuntime");
                getRuntime.setAccessible(true);
                Object runtime = getRuntime.invoke(null);
                Method setExemptions = runtimeClass.getDeclaredMethod(
                        "setHiddenApiExemptions", String[].class);
                setExemptions.setAccessible(true);
                setExemptions.invoke(runtime, new Object[] { new String[] { "L" } });
            } catch (Throwable ignored) {
                Log.w(TAG, "hidden API exemption failed");
            }
        }
    }

    private static boolean classExists(String name) {
        try {
            Class.forName(name);
            return true;
        } catch (Throwable t) {
            return false;
        }
    }

    private static void setDefaultMode(View view, String modeName) {
        invokeEpd("setViewDefaultUpdateMode", view, modeName);
    }

    private static void invokeEpd(String method, View view, String modeName) {
        String[] classes = {
                "com.onyx.android.sdk.api.device.epd.EpdController",
                "com.onyx.android.sdk.device.EpdController"
        };
        for (String className : classes) {
            try {
                Class<?> epd = Class.forName(className);
                Class<?> modeClass = Class.forName(className + "$UpdateMode");
                Object mode = Enum.valueOf(modeClass.asSubclass(Enum.class), modeName);
                Method m = findMethod(epd, method, View.class, modeClass);
                if (m != null) {
                    m.invoke(null, view, mode);
                    return;
                }
            } catch (Throwable ignored) {
                // другая версия SDK или обычный Android
            }
        }
    }

    private static void invokeViewMode(View view, boolean full) {
        try {
            Method invalidate = findMethod(View.class, "invalidate", Integer.TYPE);
            if (invalidate != null) {
                invalidate.invoke(view, full ? 2 : 1);
            }
        } catch (Throwable ignored) {
            // обычный Android
        }
        try {
            Method mode = findMethod(View.class, "setDefaultUpdateMode", Integer.TYPE);
            if (mode != null) {
                mode.invoke(view, full ? 2 : 1);
            }
        } catch (Throwable ignored) {
            // обычный Android
        }
    }

    private static Object callFrontLight(String method, Object... args) {
        String[] classes = {
                "com.onyx.android.sdk.api.device.FrontLightController",
                "com.onyx.android.sdk.device.FrontLightController"
        };
        for (String className : classes) {
            Object result = invokeFlexible(className, method, args);
            if (result != Miss.VALUE) {
                return result;
            }
        }
        return Miss.VALUE;
    }

    private static Object callDevice(String method, Object... args) {
        Object result = invokeFlexible("android.onyx.hardware.DeviceController", method, args);
        if (result != Miss.VALUE) {
            return result;
        }
        result = invokeOnCurrentDevice(method, args);
        if (result != Miss.VALUE) {
            return result;
        }
        return callFrontLight(method, args);
    }

    private static Object invokeOnCurrentDevice(String method, Object... args) {
        try {
            Class<?> deviceClass = Class.forName("com.onyx.android.sdk.device.Device");
            Method current = findMethod(deviceClass, "currentDevice");
            if (current == null) {
                return Miss.VALUE;
            }
            Object device = current.invoke(null);
            if (device == null) {
                return Miss.VALUE;
            }
            return invokeOn(device, method, args);
        } catch (Throwable t) {
            return Miss.VALUE;
        }
    }

    private static Object invokeFlexible(String className, String method, Object... args) {
        Object result = invokeStatic(className, method, args);
        if (result != Miss.VALUE) {
            return result;
        }
        if (args.length > 0 && args[0] instanceof Context) {
            Object[] rest = new Object[args.length - 1];
            System.arraycopy(args, 1, rest, 0, rest.length);
            return invokeStatic(className, method, rest);
        }
        return Miss.VALUE;
    }

    private static Object invokeStatic(String className, String method, Object... args) {
        try {
            Class<?> cls = Class.forName(className);
            return invokeOn(cls, null, method, args);
        } catch (Throwable t) {
            return Miss.VALUE;
        }
    }

    private static Object invokeOn(Object target, String method, Object... args) {
        return invokeOn(target.getClass(), target, method, args);
    }

    private static Object invokeOn(Class<?> cls, Object target, String method, Object... args) {
        Method[] methods = concat(cls.getMethods(), cls.getDeclaredMethods());
        for (Method candidate : methods) {
            if (!candidate.getName().equals(method)) {
                continue;
            }
            Class<?>[] types = candidate.getParameterTypes();
            if (types.length != args.length) {
                continue;
            }
            Object[] coerced = coerce(types, args);
            if (coerced == null) {
                continue;
            }
            try {
                candidate.setAccessible(true);
                Object value = candidate.invoke(target, coerced);
                return value == null ? Boolean.TRUE : value;
            } catch (Throwable ignored) {
                // другая перегрузка
            }
        }
        return Miss.VALUE;
    }

    private static Method findMethod(Class<?> cls, String name, Class<?>... types) {
        try {
            Method method = cls.getMethod(name, types);
            method.setAccessible(true);
            return method;
        } catch (Throwable ignored) {
            try {
                Method method = cls.getDeclaredMethod(name, types);
                method.setAccessible(true);
                return method;
            } catch (Throwable ignored2) {
                return null;
            }
        }
    }

    private static Method[] concat(Method[] a, Method[] b) {
        Method[] out = new Method[a.length + b.length];
        System.arraycopy(a, 0, out, 0, a.length);
        System.arraycopy(b, 0, out, a.length, b.length);
        return out;
    }

    private static Object[] coerce(Class<?>[] types, Object[] args) {
        Object[] out = new Object[args.length];
        for (int i = 0; i < args.length; i++) {
            Object arg = args[i];
            Class<?> type = types[i];
            if (arg == null) {
                if (type.isPrimitive()) {
                    return null;
                }
                out[i] = null;
                continue;
            }
            if (type.isInstance(arg)
                    || (type == Context.class && arg instanceof Context)
                    || (type == Integer.TYPE && arg instanceof Integer)
                    || (type == Integer.class && arg instanceof Integer)
                    || (type == Boolean.TYPE && arg instanceof Boolean)) {
                out[i] = arg;
                continue;
            }
            return null;
        }
        return out;
    }

    private static Integer firstInt(Object... values) {
        for (Object value : values) {
            if (value instanceof Integer) {
                return (Integer) value;
            }
        }
        return null;
    }

    private static Integer asInt(Object value) {
        return value instanceof Integer ? (Integer) value : null;
    }
}
