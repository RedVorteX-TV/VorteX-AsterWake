package dev.nxnative.android;

import android.app.Notification;
import android.app.NotificationChannel;
import android.app.NotificationManager;
import android.app.Service;
import android.content.Context;
import android.content.Intent;
import android.os.IBinder;
import android.os.ParcelFileDescriptor;
import android.os.PowerManager;
import android.os.SystemClock;

import org.json.JSONArray;
import org.json.JSONException;
import org.json.JSONObject;

import java.io.File;
import java.io.FileOutputStream;
import java.io.IOException;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.nio.file.StandardCopyOption;
import java.nio.file.StandardOpenOption;
import java.util.Locale;

/**
 * One on-device job (ONDEVICE.md "The job model"): <work>/ondevice/job.json, the manifest the service writes as it goes and the launcher reads when the service is
 * not running. Every write goes to job.json.tmp, is synced, and is renamed over job.json (FUSE has no RENAME_EXCHANGE; a plain rename of a file is atomic), so a
 * reader or a killed process sees the old or the new file, never half of one.
 *
 * <pre>
 * { "format": 1, "title_id", "name", "version", "dump", "work", "pack": the pack folder the job writes,
 *   "apk": { "engine", "dmsh_chain", "dmsh_vk_chain", "xlate_source", "version_code" }: what the outputs depend on (a change restarts the translation, unless the pack's library was kept for the new Vulkan chain: settleKeptChain, "kept_from"),
 *   "state": "pending" | "running" | "paused" | "done" | "failed", "reason": why paused (user, battery, play, thermal, timeout) or "", "error": why failed,
 *   "step": the current step, "steps": { "&lt;step&gt;": { "state": "pending" | "running" | "done", "done", "total", "stage" } }, "code_only": true for a job with no shader translation (create / adopt codeOnly), "redo_code": an adopted job that rewrites the code (adopt; redoesCode), "updated": ms,
 *   "program": n &gt; 0 for a job of program n of the dump instead of the game (a Switch 2 Edition's program 1 without a profile: DumpCheck, pack_android.py --program; absent for the game) }
 * </pre>
 * A "running" job whose service is gone (the process was killed, the phone rebooted) is resumed by the service (START_STICKY) or the launcher's Resume.
 */
final class Job {
    static final int FORMAT = 2;   // 2: the shaders step writes the library too (vk_android_build.py's result cache); 1 had a library step of its own
    static final String[] STEPS = {"identify", "rewrite", "split", "shaders", "pack"};
    static String stepText(int i) {
        String[] t = {Tx.s(R.string.prepare_step_checking_the_dump), Tx.s(R.string.prepare_step_rewriting_the_game_s_code),
                      Tx.s(R.string.prepare_step_finding_the_shaders), Tx.s(R.string.prepare_step_translating_shaders),
                      Tx.s(R.string.prepare_step_finishing_the_pack)};   // read at each use: the language can change while the process lives
        return t[i];
    }
    /** Each step's share of the progress bar, roughly its time on the phone (ONDEVICE.md "Time and power"); the shaders' share is counted by shader */
    private static final int[] WEIGHT = {1, 5, 12, 78, 4};
    static final int REWRITE = 1, SHADERS = 3, PACK = 4;
    private static final double ARCHIVE_SHARE = 0.9;
    /** The steps whose outputs depend on the APK's shader chain: a job made by another APK starts them over */
    static final int FIRST_CHAIN_STEP = SHADERS;
    /**
     * Which steps use each step's checked outputs (Outputs.redo): the pack step takes the rewrite's code from the pack folder (--keep-code) and the shaders step's
     * library (--shader-cache). The split's outputs are the shaders step's own check (PackService.step); identify writes nothing.
     */
    private static final int[][] USES = {null, {PACK}, null, {PACK}, null};

    final File file;
    private JSONObject o;
    private PrepareProgress.Rate rate = new PrepareProgress.Rate();

    private Job(File file, JSONObject o) {
        this.file = file;
        this.o = o;
    }

    static File fileOf(File work) { return new File(new File(work, "ondevice"), "job.json"); }

    /**
     * A new job for a checked dump; not written yet. pack: where its pack goes, the app's packs/&lt;title ID&gt; (AppStorage.pack); the working files stay in the
     * dump's work folder (&lt;dump&gt;/../&lt;id&gt;-work/ondevice)
     */
    static Job create(DumpCheck.Result r, File appPack) throws JSONException { return create(r, appPack, false); }

    /**
     * codeOnly: a Prepare with no shader translation (the default for a game the shader layer covers, ShaderLibs.layerCovers): identify, rewrite and pack, with the shader
     * steps (split, shaders) recorded done as not wanted and the pack made without a library (pack_android.py --optional-shaders). The job ends "done" and the game plays,
     * building its shaders while it runs; the translation of the whole set is a later job the player starts (adopt with shaders). Job.json "code_only"
     */
    static Job create(DumpCheck.Result r, File appPack, boolean codeOnly) throws JSONException {
        JSONObject o = new JSONObject().put("format", FORMAT).put("title_id", r.titleId).put("name", Profile.of(r.titleId) != null ? Profile.of(r.titleId).name : r.titleId).put("version", r.version)
                .put("dump", r.dump.getPath()).put("work", r.work.getPath()).put("apk", apk()).put("state", "pending").put("reason", "").put("error", "")
                .put("step", STEPS[0]).put("created", System.currentTimeMillis()).put("try_anyway", r.untested);
        if (r.buildKey != null) o.put("generated_build", r.buildKey);
        if (r.program > 0) o.put("program", r.program);   // kept in job.json: a resumed job checks and packs the same program
        // the fake engine never writes over a real pack: its pack is a placeholder in ondevice/
        File pack = "fake".equals(BuildConfig.NX_PACK_ENGINE) ? new File(r.work, "ondevice/fake-pack") : appPack;
        o.put("pack", pack.getPath());
        o.put("own_pack", isNew(pack));
        JSONObject steps = new JSONObject();
        for (String s : STEPS) steps.put(s, new JSONObject().put("state", "pending").put("done", 0).put("total", 0).put("stage", ""));
        o.put("steps", steps);
        Job j = new Job(fileOf(r.work), o);
        if (codeOnly) j.codeOnly(true);
        return j;
    }

    /**
     * A job for a pack that is already there (PackCheck): ready (every step done, its pack that folder), or with what does not fit redone in that folder: the code
     * (rewrite and pack; the shader library in the pack is kept), the shaders (split, shaders, pack; the code is kept), or both. The simulated engine never writes
     * into a real pack: its rebuild goes to ondevice/fake-pack.
     */
    static Job adopt(DumpCheck.Result r, File packDir, boolean code, boolean shaders) throws JSONException {
        Job j = create(r, packDir);
        boolean fake = "fake".equals(BuildConfig.NX_PACK_ENGINE);
        boolean ready = !code && !shaders;
        if (ready || !fake) j.o.put("pack", packDir.getPath());
        for (String s : STEPS) {
            boolean shaderStep = s.equals("split") || s.equals("shaders");
            if (ready || s.equals("identify") || !code && s.equals("rewrite") || !shaders && shaderStep) j.stepState(s, "done");
        }
        // the code only: the pack step takes the library already in the pack (pack_android.py --shader-cache <pack>/shaders: current there, so it stays as it is)
        if (!shaders && !ready && !fake) j.o.put("shader_cache", new File(packDir, "shaders").getPath());
        // the code only, and the pack has no library of this APK's version: nothing to take (the pack step packs without, --optional-shaders), the shader steps are not wanted
        if (!shaders && !ready && Pack.libraryOf(packDir) == null) j.codeOnly(true);
        if (ready) j.o.put("state", "done");
        j.o.put("adopted", packDir.getPath());
        j.o.put("redo_code", code);
        return j;
    }

    static Job read(File f) throws IOException {
        try {
            JSONObject o = new JSONObject(new String(Files.readAllBytes(f.toPath()), StandardCharsets.UTF_8));
            if (o.optInt("format") != FORMAT) throw new IOException(f + ": job format " + o.optInt("format") + ", this app writes " + FORMAT);
            return new Job(f, o);
        } catch (JSONException e) {
            throw new IOException(f + ": " + e.getMessage());
        }
    }

    /** A job as the service sends it (the same JSON) */
    static Job of(File f, String json) {
        try {
            return new Job(f, new JSONObject(json));
        } catch (JSONException e) {
            return null;
        }
    }

    /** What this APK's outputs depend on (ONDEVICE.md "Versions") */
    static JSONObject apk() {
        try {
            return new JSONObject().put("engine", BuildConfig.NX_PACK_ENGINE).put("dmsh_chain", BuildConfig.NX_DMSH_CHAIN).put("dmsh_vk_chain", BuildConfig.NX_DMSH_VK_CHAIN)
                    .put("xlate_source", BuildConfig.NX_XLATE_SOURCE).put("version_code", BuildConfig.VERSION_CODE);
        } catch (JSONException e) {
            throw new IllegalStateException(e);
        }
    }

    /** Whether the job's translated shaders came from another chain (or engine) than this APK's: then they are translated again */
    synchronized boolean apkChanged() {
        if (codeOnly()) return false;   // no translated shaders in it
        JSONObject a = o.optJSONObject("apk"), b = apk();
        if (a == null) return true;
        for (String k : new String[] {"engine", "dmsh_chain", "dmsh_vk_chain", "xlate_source"}) if (!b.optString(k).equals(a.optString(k))) return true;
        return false;
    }

    /**
     * Whether the pack's library settles the job's shader step although apkChanged says otherwise: the job finished every step (its pack is published), the APK's versions
     * differ from the job's only in dmsh_vk_chain, and the library the host plays from the pack is this version's and was kept for it (a known transition or a sampled keep:
     * ShaderLibs.keptFor). The game plays that library and the layer verifies what is played (android/SHADERS.md "Known transitions"), so translating the whole set again
     * would only rebuild what the keep took over. A library that was not kept, or none, does not settle it: that job still translates
     */
    synchronized boolean keptLibrarySettles() {
        if (codeOnly() || next() >= 0) return false;
        JSONObject a = o.optJSONObject("apk"), b = apk();
        if (a == null || b.optString("dmsh_vk_chain").equals(a.optString("dmsh_vk_chain"))) return false;
        for (String k : new String[] {"engine", "dmsh_chain", "xlate_source"}) if (!b.optString(k).equals(a.optString(k))) return false;
        return ShaderLibs.keptFor(pack(), titleId(), BuildConfig.NX_DMSH_VK_CHAIN);
    }

    /**
     * Records this APK in the job when the pack's kept library settles its shader step (keptLibrarySettles), so apkChanged no longer asks for a translation; "kept_from" keeps
     * the Vulkan chain it was made with. The caller saves the job. → that older chain, null when nothing changed
     */
    synchronized String settleKeptChain() {
        if (!keptLibrarySettles()) return null;
        String old = o.optJSONObject("apk").optString("dmsh_vk_chain");
        try {
            o.put("apk", apk()).put("kept_from", old);
        } catch (JSONException e) {
            throw new IllegalStateException(e);
        }
        return old;
    }

    /**
     * Whether a job sent back to its shader step by a chain move (resetChainSteps: a run of a finished job whose Vulkan chain was older, before settleKeptChain existed, or one
     * that stopped in its steps under the older APK) is to end with what its pack already holds: the pack plays a library kept for this chain. job.json does not keep the apk
     * it had before the reset, so the narrowest signs that are safe stand in for it: the job records this APK (apkChanged false) and is not code-only, its next step is the
     * split, the shaders or the pack (identify and rewrite done), its pack's library of this version passes ShaderLibs.keptFor, the job was created before that library was
     * kept (the marker's time: a full build the player starts after the keep is not cut short), and its pack is complete as Play judges it (publishedPack). A first Prepare
     * (no complete pack) or a pack with no kept library never qualifies
     */
    boolean keptLibraryEndsReset() {
        synchronized (this) {
            int n = next();
            if (codeOnly() || apkChanged() || n < SHADERS - 1) return false;
        }
        File keep = new File(pack(), "shaders/v-" + BuildConfig.NX_DMSH_VK_CHAIN + "/" + ShaderLibs.KEEP_FILE);
        if (!keep.isFile() || keep.lastModified() <= created()) return false;
        return ShaderLibs.keptFor(pack(), titleId(), BuildConfig.NX_DMSH_VK_CHAIN) && publishedPack();
    }

    /** Records the remaining steps done (keptLibraryEndsReset: the pack already holds their result); the shader results of the reset run stay until the job ends done */
    synchronized void endWithKeptLibrary() {
        for (int i = Math.max(next(), 0); i < STEPS.length; i++) stepState(STEPS[i], "done");
    }

    /** Starts the chain's steps over with this APK's versions; the caller deletes their outputs */
    synchronized void resetChainSteps() throws JSONException {
        o.remove("gpu_complete");
        o.remove("gpu_recheck");
        if (codeOnly()) {   // no shader step to start over: nothing of the job depends on the chain
            o.put("apk", apk());
            return;
        }
        // Generated maps depend on the scanner shipped with the app. An older completed split may omit
        // entire mounts. Keep a curated split when its outputs are still present.
        int from = buildKey() == null && Outputs.complete(new File(dir(), "split")) ? FIRST_CHAIN_STEP : FIRST_CHAIN_STEP - 1;
        for (int i = from; i < STEPS.length; i++) o.getJSONObject("steps").put(STEPS[i], new JSONObject().put("state", "pending").put("done", 0).put("total", 0).put("stage", ""));
        o.remove("shader_cache");
        o.put("apk", apk());
        if ("done".equals(state())) o.put("state", "paused").put("reason", "apk");
    }

    synchronized void save() throws IOException {
        try {
            o.put("updated", System.currentTimeMillis());
        } catch (JSONException e) {
            throw new IOException(e);
        }
        File dir = file.getParentFile();
        if (!dir.isDirectory() && !dir.mkdirs()) throw new IOException("cannot make " + dir);
        File tmp = new File(dir, file.getName() + ".tmp");
        try (FileOutputStream out = new FileOutputStream(tmp)) {
            out.write(o.toString(1).getBytes(StandardCharsets.UTF_8));
            out.getFD().sync();
        } catch (JSONException e) {
            throw new IOException(e);
        }
        Files.move(tmp.toPath(), file.toPath(), StandardCopyOption.ATOMIC_MOVE, StandardCopyOption.REPLACE_EXISTING);
    }

    synchronized String json() { return o.toString(); }

    synchronized String state() { return o.optString("state"); }
    synchronized String reason() { return o.optString("reason"); }
    synchronized String error() { return o.optString("error"); }
    synchronized String name() { return o.optString("name"); }
    synchronized String titleId() { return o.optString("title_id"); }
    synchronized long version() { return o.optLong("version"); }
    synchronized long updated() { return o.optLong("updated"); }
    synchronized long created() { return o.optLong("created"); }
    synchronized File dump() { return new File(o.optString("dump")); }
    synchronized File work() { return new File(o.optString("work")); }
    synchronized File pack() { return new File(o.optString("pack")); }
    /** The dump's program the job prepares: 0 the game, n &gt; 0 program n (create; DumpCheck.Result.program) */
    synchronized int program() { return o.optInt("program"); }

    /** pack_android.py's arguments with --program n for a job of program n &gt; 0 (it then packs that program's own version, whatever --version says); as they are for the game's */
    String[] programArgs(String[] argv) {
        int n = program();
        if (n == 0) return argv;
        String[] out = java.util.Arrays.copyOf(argv, argv.length + 2);
        out[argv.length] = "--program";
        out[argv.length + 1] = String.valueOf(n);
        return out;
    }
    // Only the private variant build supplies extra arguments. Ordinary job manifests can never redirect a rewrite.
    private String[] modArgs = {};
    String[] modArgs() { return modArgs; }

    void reuseShaders(File normalPack) throws JSONException {
        o.put("shader_cache", new File(normalPack, "shaders").getPath());
    }

    String[] rewriteArgs() {
        String[] args = modArgs();
        String[] base = programArgs(new String[] {dump().getPath(), "--version", String.valueOf(version()), "--out", pack().getPath(),
                args.length == 0 ? "--code-only" : "--optional-shaders", "-j", "1", "--in-process"});
        if (args.length == 0) return base;
        // Finish the variant in the same invocation, with a read-only shader cache.
        java.util.List<String> all = new java.util.ArrayList<>(java.util.Arrays.asList(base));
        all.add("--shader-cache");
        all.add(shaderCache().getPath());
        java.util.Collections.addAll(all, args);
        return all.toArray(new String[0]);
    }

    /** A job with no shader translation (create / adopt codeOnly): its split and shaders steps are done as not wanted, and its pack step packs without a library when none is current */
    synchronized boolean codeOnly() { return o.optBoolean("code_only"); }

    /** Whether the job makes the game's code: a whole Prepare, or an adopted pack's code update (adopt's redo_code; an adopted job from before that field: no) */
    synchronized boolean redoesCode() { return o.optBoolean("redo_code", !o.has("adopted")); }

    synchronized void retryRewrite(boolean staleSurvey) {
        try { o.put("redo_code", true); }
        catch (JSONException e) { throw new IllegalStateException(e); }
        stepState("rewrite", "pending");
        if (staleSurvey) {
            stepState("split", "pending");
            stepState("shaders", "pending");
            o.remove("shader_cache");   // pack the library built from the new survey
        }
        stepState("pack", "pending");
    }

    synchronized void codeOnly(boolean on) {
        try {
            o.put("code_only", on);
            if (on) for (String s : STEPS) if (s.equals("split") || s.equals("shaders")) stepState(s, "done");
        } catch (JSONException e) {
            throw new IllegalStateException(e);
        }
    }

    /** The folder of shader libraries (v-<V>/) the pack step copies from: the job's own build (ondevice/lib), or the pack's shaders/ when only the code is redone */
    synchronized File shaderCache() { String s = o.optString("shader_cache", ""); return s.isEmpty() ? new File(dir(), "lib") : new File(s); }

    /** A folder the job may call its own (and so offer to delete): one that does not exist yet, or is empty, when the job is made */
    static boolean isNew(File dir) {
        String[] l = dir.list();
        return !dir.exists() || l != null && l.length == 0;
    }

    /** Whether the job made its pack folder (own_pack): a folder that was there before, a Mac pack say, is the user's and is never deleted by the app */
    synchronized boolean ownsPack() { return o.optBoolean("own_pack", false) && adopted().isEmpty(); }

    /** Another pack folder for a new job (Ondevice's ondevice_pack: agents' test runs, never the app's packs/&lt;id&gt; or a pack beside the dump) */
    synchronized void pack(File dir) {
        try {
            o.put("own_pack", isNew(dir));
            o.put("pack", dir.getPath());
        } catch (JSONException e) {
            throw new IllegalStateException(e);
        }
    }
    File dir() { return file.getParentFile(); }
    /** The pack folder this job took over as it was (Job.adopt), "" when the job makes its own */
    synchronized String adopted() { return o.optString("adopted", ""); }

    synchronized void state(String state, String reason, String error) {
        try {
            o.put("state", state).put("reason", reason == null ? "" : reason).put("error", error == null ? "" : error);
            o.remove("reason_detail");
            o.remove("go_on");
            o.remove("error_detail");
            o.remove("fix");
            o.remove("fail_apk");
        } catch (JSONException e) {
            throw new IllegalStateException(e);
        }
    }

    /** Failed, with the card's short text, the technical part for Details and what the card offers (PrepareText.Failure) */
    synchronized void fail(PrepareText.Failure f) {
        state("failed", null, f.text);
        try {
            o.put("error_detail", f.detail).put("fix", f.fix);
        } catch (JSONException e) {
            throw new IllegalStateException(e);
        }
    }

    /**
     * The install of this app a FIX_UPDATE failure happened under (PackService: the package's lastUpdateTime). The card offers no Retry while the same install is
     * there; after another (a fixed build may keep every chain version apkChanged compares) it offers Retry again
     */
    synchronized void failApk(long installed) {
        try {
            o.put("fail_apk", installed);
        } catch (JSONException e) {
            throw new IllegalStateException(e);
        }
    }

    /** Whether this job failed because this very app build is broken (PrepareText.FIX_UPDATE) and the app has not been installed again since */
    synchronized boolean brokenApk(long installed) { return "failed".equals(state()) && PrepareText.FIX_UPDATE.equals(fix()) && o.optLong("fail_apk", -1) == installed; }

    /** The app's install time (lastUpdateTime: a new one at every install, even of the same version), -1 when it cannot be read */
    static long installed(android.content.Context c) {
        try {
            return c.getPackageManager().getPackageInfo(c.getPackageName(), 0).lastUpdateTime;
        } catch (Exception e) {
            return -1;
        }
    }

    /** What a failed job's card offers (PrepareText.FIX_*): an older job, which had no "fix", gets Retry */
    synchronized String fix() { return o.optString("fix", PrepareText.FIX_RETRY); }

    /** Details of a failed job: the technical part of why (an older job's whole message), and the game, version and folders */
    synchronized String errorDetail() {
        String d = "failed".equals(state()) ? PrepareText.failedDetail(error(), o.optString("error_detail"), o.has("fix")) : "";
        return (d.isEmpty() ? "" : d + "\n\n") + "Game: " + name() + " (" + titleId() + "), " + Profile.versionName(version()) + (tryAnyway() ? ", Try anyway" : "")
                + "\nDump: " + dump() + "\nPack: " + pack() + "\nWorking files: " + dir() + "\nLogs: " + new File(dir(), "logs");
    }

    /**
     * Try anyway (the player's choice, after a warning): a dump of a build the profile does not list is prepared from its newest version, the split's shaders need
     * not be the profile's list byte for byte (vk_android_build.py still finds each shader by its key), and the library may lack shaders that did not translate
     */
    synchronized boolean tryAnyway() { return o.optBoolean("try_anyway", false); }

    synchronized void tryAnyway(boolean on) {
        try {
            o.put("try_anyway", on);
        } catch (JSONException e) {
            throw new IllegalStateException(e);
        }
    }

    /** Try anyway: {shaders the dump's game version lacks, shaders to build} from the shaders step (PrepareText.missingShaders), {0, 0} when none */
    synchronized long[] shadersMissing() {
        JSONArray a = o.optJSONArray("shaders_missing");
        return a == null ? new long[] {0, 0} : new long[] {a.optLong(0), a.optLong(1)};
    }

    synchronized void shadersMissing(long n, long of) {
        try {
            o.put("shaders_missing", new JSONArray().put(n).put(of));
        } catch (JSONException e) {
            throw new IllegalStateException(e);
        }
    }

    /** What the service read when it paused by itself (PackPolicy.readings), and whether Go on anyway lifts this pause; cleared by the next state */
    synchronized void reasonDetail(String readings, boolean goOn) {
        try {
            o.put("reason_detail", readings).put("go_on", goOn);
        } catch (JSONException e) {
            throw new IllegalStateException(e);
        }
    }

    synchronized String reasonDetail() { return o.optString("reason_detail"); }

    /** A pause Go on anyway lifts: the service's heat pause below CRITICAL (PackPolicy.canOverride) */
    synchronized boolean canGoOn() { return "paused".equals(state()) && o.optBoolean("go_on", false); }

    private JSONObject step(String s) {
        JSONObject steps = o.optJSONObject("steps");
        JSONObject j = steps == null ? null : steps.optJSONObject(s);
        return j != null ? j : new JSONObject();
    }

    synchronized String stepState(String s) { return step(s).optString("state", "pending"); }

    synchronized void stepState(String s, String state) {
        try {
            JSONObject j = step0(s).put("state", state);
            if ("pack".equals(s) && !"done".equals(state)) o.remove("gpu_complete");
            if (state.equals("running")) {   // a step that starts again: what an earlier run of it last said is not what this one does
                o.put("step", s);
                j.remove("note"); j.remove("note_at"); j.put("seen", System.currentTimeMillis());
                j.remove("progress_at"); j.remove("progress_detail"); j.remove("rewrite_phase");
                j.put("started", SystemClock.elapsedRealtime()).put("stage", "").put("done", 0)
                        .put("total", s.equals("identify") ? 1 : 0).put("eta", -1);
                rate = new PrepareProgress.Rate();
            }
        } catch (JSONException e) {
            throw new IllegalStateException(e);
        }
    }

    /**
     * One more start of step s (its "starts" in job.json, saved with the step's running state): a start the process did not live through to the step's end
     * (Android ended it, most likely for memory: the rewrite peaks at 2.7 GB) stays counted, so a sticky restart cannot loop on it. → the starts so far
     */
    synchronized int start(String s) {
        try {
            JSONObject j = step0(s);
            int n = j.optInt("starts", 0) + 1;
            j.put("starts", n);
            return n;
        } catch (JSONException e) {
            throw new IllegalStateException(e);
        }
    }

    /** The step ended in this process (done, failed, paused): its unfinished starts are forgotten. All steps' when the user starts the job again (Retry, Resume) */
    synchronized void ended(String s) { try { step0(s).put("starts", 0); } catch (JSONException e) { throw new IllegalStateException(e); } }

    synchronized void endedAll() { for (String s : STEPS) ended(s); }

    /** A step's count from the tool's progress lines */
    synchronized void stepProgress(String s, long done, long total, String stage) {
        stepProgress(s, new PrepareProgress.Line(done, total, stage == null ? "" : stage, ""));
    }

    synchronized void stepProgress(String s, PrepareProgress.Line progress) {
        try {
            long now = System.currentTimeMillis();
            String kind = progress.kind;
            JSONObject j = step0(s).put("done", progress.done).put("total", progress.total).put("stage", kind)
                    .put("progress_detail", progress.detail).put("note_current", false).put("seen", now);
            boolean timed = s.equals("split") || kind.equals("code") || kind.equals("translate") || kind.equals("keep") || kind.equals("pack-mb");
            long eta = timed ? rate.update(SystemClock.elapsedRealtime(), progress.done, progress.total, kind.endsWith("%") ? "" : kind) : -1;
            j.put("eta", eta).put("moved", rate.moved);
        } catch (JSONException e) {
            throw new IllegalStateException(e);
        }
    }

    synchronized void rewritePhase(String phase) {
        try { step0(STEPS[REWRITE]).put("rewrite_phase", phase); }
        catch (JSONException e) { throw new IllegalStateException(e); }
    }

    /**
     * What the step's tool says it is doing now: its "stage: <text>" lines (the tools print one at each phase, and a count in it at most twice a second during a long
     * one), shown on the card with the step's name so a long phase does not look stalled (PrepareText.withNote)
     */
    synchronized void stepNote(String s, String text) {
        try {
            long now = System.currentTimeMillis();
            JSONObject j = step0(s).put("note", text).put("note_current", true).put("seen", now);
            if (s.equals(STEPS[REWRITE])) j.remove("rewrite_phase");
            if (s.equals(STEPS[PACK])) {
                PrepareProgress.Line progress = PrepareProgress.pack(text);
                if (progress != null) stepProgress(s, progress);
                else j.put("eta", -1);
            }
        } catch (JSONException e) {
            throw new IllegalStateException(e);
        }
    }

    /** The current step's last stage line, "" when it has none or a progress line came after it (the count then says more) */
    private String note(int i) {
        JSONObject j = step(STEPS[i]);
        String n = j.optString("note");
        return j.optBoolean("note_current", j.optLong("progress_at") <= j.optLong("note_at")) ? n : "";
    }

    /** " · still working, last update 3 min ago" when the running step's tool has printed nothing for a minute or more (PrepareText.quietText), else "" */
    synchronized String quietText() {
        if (!"running".equals(state())) return "";
        long seen = step(STEPS[current()]).optLong("seen");
        return seen <= 0 ? "" : PrepareText.quietText((System.currentTimeMillis() - seen) / 1000);
    }

    private JSONObject step0(String s) throws JSONException {
        JSONObject steps = o.optJSONObject("steps");
        if (steps == null) o.put("steps", steps = new JSONObject());
        JSONObject j = steps.optJSONObject(s);
        if (j == null) steps.put(s, j = new JSONObject().put("state", "pending").put("done", 0).put("total", 0).put("stage", ""));
        return j;
    }

    /** The modules the rewrite step wrote into the pack (recorded when it is done); a job from before the record, or one that took over a pack's code, has main */
    synchronized java.util.List<String> codeModules() {
        JSONArray a = o.optJSONArray("code_modules");
        java.util.List<String> out = new java.util.ArrayList<>();
        if (a != null) for (int i = 0; i < a.length(); i++) if (!a.optString(i).isEmpty()) out.add(a.optString(i));
        if (out.isEmpty()) out.add("main");   // every game has one
        return out;
    }

    /** Records the modules the rewrite step wrote (Outputs.codeModules of the pack after the step) */
    synchronized void codeModules(java.util.List<String> modules) {
        try {
            o.put("code_modules", new JSONArray(modules));
        } catch (JSONException e) {
            throw new IllegalStateException(e);
        }
    }

    /**
     * Steps recorded done whose outputs went while a later step still needs them (Outputs.redo) are set pending again, with the steps made from them: the
     * rewrite when the pack folder lost its code (job.json is on shared storage beside the dump; the app's packs/&lt;id&gt; goes when the app is uninstalled, BananaNative
     * issue #3), the shaders step when its library is not in the folder the pack step copies from. Finished shader results (xlate/) stay: the shaders step rebuilds
     * the library from them. → the steps set pending, empty when every output is there
     */
    synchronized java.util.List<String> dropMissing() {
        int n = STEPS.length;
        boolean[] done = new boolean[n], present = new boolean[n];
        for (int i = 0; i < n; i++) { done[i] = "done".equals(stepState(STEPS[i])); present[i] = true; }
        present[REWRITE] = Outputs.codeComplete(pack(), codeModules());
        present[SHADERS] = codeOnly() || Outputs.libraryComplete(shaderCache(), BuildConfig.NX_DMSH_VK_CHAIN);   // a code-only job has no library to lose
        boolean[] r = Outputs.redo(done, present, USES);
        java.util.List<String> out = new java.util.ArrayList<>();
        try {
            for (int i = 0; i < n; i++) {
                if (!r[i]) continue;
                o.getJSONObject("steps").put(STEPS[i], new JSONObject().put("state", "pending").put("done", 0).put("total", 0).put("stage", ""));
                // a library taken from the pack (Job.adopt, code only) that went with it: the shaders step builds its own in ondevice/lib
                if (i == SHADERS) o.remove("shader_cache");
                out.add(STEPS[i]);
            }
        } catch (JSONException e) {
            throw new IllegalStateException(e);
        }
        return out;
    }

    /**
     * Whether the job translates the whole shader set and stopped in it (paused or failed, its next step the split or the shaders): for a game the shader layer covers it
     * can finish without them (codeOnly: the pack step packs with no library), so a translation that keeps failing or waiting never keeps the game from playing
     */
    synchronized boolean canSkipShaders() {
        if (codeOnly() || !("paused".equals(state()) || "failed".equals(state()))) return false;
        int n = next();
        return n >= 0 && (STEPS[n].equals("split") || STEPS[n].equals("shaders"));
    }

    /** The first step not done, -1 when all are */
    synchronized int next() {
        for (int i = 0; i < STEPS.length; i++) if (!"done".equals(stepState(STEPS[i]))) return i;
        return -1;
    }

    /** Pack publication is durable across a paused or interrupted GPU pass. */
    synchronized boolean preparesGpu() { return !codeOnly() && !"fake".equals(BuildConfig.NX_PACK_ENGINE); }
    synchronized boolean gpuPhase() { return preparesGpu() && next() < 0 && !"done".equals(state()); }
    boolean publishedPack() {
        try {
            Pack p = Pack.read(pack());
            if (!titleId().equals(p.titleId) || p.unfinishedModule() != null) return false;
            if (buildKey() != null && (p.simulated || !buildKey().equals(p.generatedKey()))) return false;
            return (buildKey() == null && codeOnly()) || Pack.libraryProblem(pack(), titleId()) == null;
        } catch (IOException e) { return false; }
    }

    synchronized String gpuStepText() {
        String message = note(PACK);
        return message.isEmpty() ? Tx.s(R.string.prepare_gpu) : message;
    }

    boolean needsPublishedGpuPass(Context context) {
        if (!preparesGpu() || next() >= 0 || apkChanged()) return false;
        if (gpuCompleteFor(context)) return false;
        return publishedPack();
    }

    boolean gpuCompleteFor(Context context) {
        if (!gpuComplete()) return false;
        ComputeProgress progress = ComputeProgress.forBuild(context, titleId(), buildKey());
        return progress != null && progress.done == progress.total;
    }

    synchronized boolean gpuComplete() { return o.optBoolean("gpu_complete"); }
    synchronized boolean gpuRecheck() { return o.optBoolean("gpu_recheck"); }
    synchronized boolean interruptedGpuPass() {
        return gpuPhase() && !gpuUserPaused() && ("running".equals(state()) || "paused".equals(state())
                && ("game".equals(reason()) || "battery".equals(reason()) || "thermal".equals(reason())));
    }
    boolean homeGpuPass(Context c) {
        if (gpuUserPaused()) return false;
        if (!"done".equals(state()) && !interruptedGpuPass()) return false;
        if (interruptedGpuPass() && gpuCompleteFor(c))
            return preparesGpu() && next() < 0 && !apkChanged() && publishedPack();
        return needsPublishedGpuPass(c);
    }
    synchronized void startGpuRecheck() {
        try { o.put("gpu_recheck", true); }
        catch (JSONException e) { throw new IllegalStateException(e); }
        state("running", null, null);
    }
    synchronized void deferGpuForPlay() {
        state("paused", "game", null);
    }
    synchronized boolean gpuUserPaused() { return o.optBoolean("gpu_user_pause"); }
    synchronized void pauseGpuByUser() {
        try { o.put("gpu_user_pause", true); }
        catch (JSONException e) { throw new IllegalStateException(e); }
        state("paused", "user", null);
    }
    synchronized void resumeGpuByUser() { o.remove("gpu_user_pause"); }
    synchronized void finishGpu() {
        o.remove("gpu_recheck");
        try { o.put("gpu_complete", true); }
        catch (JSONException e) { throw new IllegalStateException(e); }
    }

    /** The step to show: the running one, else the next to run, else the last */
    /** The step the job is at (or ended at): "rewrite", "shaders", "pack", ... */
    synchronized String currentStep() { return o.optString("step"); }

    synchronized int current() {
        int i = java.util.Arrays.asList(STEPS).indexOf(o.optString("step"));
        int n = next();
        if (n < 0) return STEPS.length - 1;
        return i >= 0 && "running".equals(stepState(STEPS[i])) ? i : n;
    }

    /** 0..1 over all steps, each by its weight and its own count */
    synchronized double overall() {
        double sum = 0, all = 0;
        for (int i = 0; i < STEPS.length; i++) {
            if (codeOnly() && (i == SHADERS || STEPS[i].equals("split"))) continue;   // not part of this job
            all += WEIGHT[i];
            JSONObject j = step(STEPS[i]);
            if ("done".equals(j.optString("state"))) sum += WEIGHT[i];
            else if (j.optLong("total") > 0 && !(i == SHADERS && keeping())) {
                double fraction = Math.min(1.0, (double) j.optLong("done") / j.optLong("total"));
                switch (j.optString("stage")) {
                    case "archives": fraction *= ARCHIVE_SHARE; break;
                    case "archive-files": fraction = ARCHIVE_SHARE + (1 - ARCHIVE_SHARE) * fraction; break;
                    case "pack-mb": fraction = (1 + fraction) / 3; break;
                    default: break;
                }
                sum += WEIGHT[i] * fraction;
            }
        }
        return sum / all;
    }

    synchronized long stepDone(int i) { return step(STEPS[i]).optLong("done"); }
    synchronized long stepTotal(int i) { return step(STEPS[i]).optLong("total"); }

    /** The shaders translated so far and their total (the game's profile's shader map, Profile.shaderTotal, until the tool says its own) */
    synchronized long shadersDone() { return "done".equals(stepState(STEPS[SHADERS])) ? shadersTotal() : stepDone(SHADERS); }
    // the tool's total once it reported one: the shaders it translates (a delta update keeps the others, android/SHADERS.md#delta-updates), else the profile's count
    synchronized long shadersTotal() { long t = stepTotal(SHADERS); Profile p = profile(); return t > 1 || !step(STEPS[SHADERS]).optString("stage").isEmpty() ? t : p != null ? p.shaderTotal : 0; }

    /**
     * Whether the shaders step is writing out the shaders a delta update keeps from the older library (vk_android_build.py's "progress <n> <of> keep" lines, before
     * the translation's own count): its count is of those, not of the shaders to translate
     */
    synchronized boolean keeping() { return "keep".equals(step(STEPS[SHADERS]).optString("stage")) && !"done".equals(stepState(STEPS[SHADERS])); }

    /** Shaders still to translate */
    synchronized long shadersLeft() { return Math.max(0, shadersTotal() - shadersDone()); }

    /** Shaders a delta update keeps unchanged from the older library (the profile's count less the tool's total), 0 for a full build or before the tool reports */
    synchronized long shadersKept() {
        if (keeping()) return 0;
        Profile p = profile();
        long t = stepTotal(SHADERS);
        return p == null || step(STEPS[SHADERS]).optString("stage").isEmpty() ? 0 : Math.max(0, p.shaderTotal - t);
    }

    /** Seconds left for the shaders step, -1 while unknown */
    synchronized long shadersEta() { return eta(SHADERS); }

    private long eta(int i) {
        JSONObject j = step(STEPS[i]);
        if (!"running".equals(state()) || current() != i || i != PACK && !note(i).isEmpty()) return -1;
        return PrepareProgress.freshEta(SystemClock.elapsedRealtime(), j.optLong("moved"), j.optLong("eta", -1));
    }

    /** "about 12 min left", "about 1 h 05 min left", "under a minute left"; "" while unknown */
    static String etaText(long s) { return PrepareProgress.etaText(s); }

    /** The shaders step's main text: delta update reuse, up-to-date state, or count during translation */
    synchronized String shadersStepText() {
        long done = shadersDone(), total = shadersTotal(), kept = shadersKept(), left = shadersLeft();
        if (total == 0 && (kept > 0 || "done".equals(stepState(STEPS[SHADERS])))) {
            return Tx.s(R.string.prepare_shaders_up_to_date_nothing_3);
        }
        if (kept > 0) {
            String base = String.format(Locale.getDefault(), "Translating %,d new shaders (the other %,d are reused)", total, kept);
            if (done > 0) {
                base += String.format(Locale.getDefault(), ": %,d of %,d · %,d left", done, total, left);
            }
            return base;
        }
        return stepText(SHADERS) + " · " + PrepareProgress.of(PrepareProgress.number(done), PrepareProgress.number(total));
    }

    /** The card's line under the bar: total progress, the current step's elapsed time and its estimate when available. */
    synchronized String detailText(boolean alive) {
        int i = current();
        boolean keep = keeping();
        boolean during = i == SHADERS && !keep && !"done".equals(stepState(STEPS[SHADERS])) && !step(STEPS[SHADERS]).optString("stage").isEmpty();
        String line = PrepareText.progressLine(Math.round(overall() * 100), during, keep ? 0 : shadersDone(), keep ? 0 : shadersTotal(), "", keep ? 0 : shadersKept());
        long started = step(STEPS[i]).optLong("started");
        long now = SystemClock.elapsedRealtime();
        return alive && "running".equals(state()) && started > 0 && now >= started
                ? line + " · " + PrepareProgress.timeText((now - started) / 1000, eta(i)) : line;
    }

    /** "Translating shaders: 12,345 of 22,852" during the shaders step ("Writing the shader library" at its end), else the step and its count when it has one */
    synchronized String stepText() {
        int i = current();
        String note = note(i);
        if (i == SHADERS) {
            String stage = step(STEPS[i]).optString("stage");
            if (!note.isEmpty())   // after the translation the step's own name would mislead: "Writing the shader library: 120 of 720 MB"
                return stage.equals("library") || stage.equals("check") || stage.equals("done") ? PrepareText.capital(note) : PrepareText.withNote(stepText(i), note, "");
            if (stage.equals("library") || stage.equals("done")) return "Writing the shader library";
            if (stage.equals("check")) return "Checking the shader library";
            if (keeping()) return PrepareText.keepText(stepDone(i), stepTotal(i));
            return shadersStepText();
        }
        long d = stepDone(i), t = stepTotal(i);
        JSONObject j = step(STEPS[i]);
        String part = j.optString("stage"), what = j.optString("note");
        if (i == REWRITE) {
            String phase = PrepareProgress.rewriteText(j.optString("rewrite_phase"));
            String text = append(stepText(i), PrepareProgress.moduleText(what));
            text = append(text, phase);
            return part.equals("code") && t > 0 ? append(text, Tx.s(R.string.prepare_progress_percent, Math.min(100, d * 100 / t))) : text;
        }
        if (i == PACK && part.equals("pack-mb") && note.isEmpty())
            return append(append(stepText(i), Tx.s(R.string.prepare_progress_copy_library)),
                    Tx.s(R.string.prepare_progress_mb, PrepareProgress.number(d), PrepareProgress.number(t)));
        if (i == PACK && part.equals("pack-tasks")) {
            String text = note.isEmpty() && j.optString("progress_detail").equals("copy")
                    ? append(stepText(i), Tx.s(R.string.prepare_progress_copy_library)) : PrepareText.withNote(stepText(i), what, "");
            return append(text, Tx.s(R.string.prepare_progress_tasks, PrepareProgress.number(d), PrepareProgress.number(t)));
        }
        if (i == 0 && t > 0) return append(stepText(i), PrepareProgress.of(PrepareProgress.number(d), PrepareProgress.number(t)));
        if (!note.isEmpty()) return PrepareText.withNote(stepText(i), note, "");
        if (part.equals("archives")) return append(append(stepText(i), PrepareProgress.archiveText(j.optString("progress_detail"))), PrepareProgress.byteText(d, t));
        if (part.equals("archive-files")) return append(stepText(i), Tx.s(R.string.prepare_progress_files, PrepareProgress.number(d), PrepareProgress.number(t)));
        if (!what.isEmpty()) return PrepareText.withNote(stepText(i), what, PrepareText.countText(STEPS[i].equals("split"), d, t, part));
        return PrepareText.stepCountText(stepText(i), STEPS[i].equals("split"), d, t, part);   // the split counts files: "Finding the shaders: 1,203 of 1,890 files"
    }

    private static String append(String text, String part) { return part.isEmpty() ? text : text + " · " + part; }

    /** One line for the screen and the notification: what the job is doing or why it stopped */
    synchronized String statusText(boolean serviceAlive) {
        String s = state();
        String step = Tx.s(R.string.prepare_progress_step, current() + 1, STEPS.length);
        switch (s) {
            case "done":
                return codeOnly() ? PrepareText.READY_CODE_ONLY() : Tx.s(R.string.prepare_ready_to_play_2);
            case "failed": return PrepareText.failedText(stepText(current()), error(), o.has("fix"));
            case "pending": return "Not started yet.";
            case "paused": return "Paused: " + reasonText(reason()) + ". " + stepText() + "." + (reasonDetail().isEmpty() ? "" : "\n" + capital(reasonDetail()) + ".")
                    + (canGoOn() && serviceAlive ? Tx.s(R.string.prepare_nif_the_phone_is_not) : "");
            case "running": return serviceAlive ? stepText() + " (" + step + ")" + quietText() + "."
                    : "Interrupted at " + stepText() + Tx.s(R.string.prepare_tap_resume_to_go_on);
            default: return s;
        }
    }

    private static String capital(String s) { return s.isEmpty() ? s : s.substring(0, 1).toUpperCase(Locale.ROOT) + s.substring(1); }

    static String reasonText(String r) {
        switch (r) {
            case "user": return "by you";
            case "game": return Tx.s(R.string.prepare_gpu_wait_game);
            case "play": return Tx.s(R.string.prepare_wait_play);
            case "battery": return "battery below 20 %: plug in the charger to go on";
            case "thermal": return "the phone reports it is too hot: it goes on when it has cooled";
            case "timeout": return "Android's daily limit for background work: open the app and tap Resume";
            case "refused": return "Android did not let it start in the background: open the app and tap Resume";
            case "apk": return "the app was updated with other shader tools: the shaders are translated again";
            default: return r.isEmpty() ? "stopped" : r;
        }
    }

    synchronized String buildKey() { return o.has("generated_build") ? o.optString("generated_build") : null; }

    Profile profile() {
        String key = buildKey();
        return key == null ? Profile.of(titleId()) : Profile.forBuild(titleId(), key);
    }

    private String cacheKey() {
        String key = buildKey();
        if (key == null) return titleId();
        if (Profile.gamesDir(titleId(), key) == null) throw new IllegalStateException("Invalid generated build in job");
        return titleId() + "-" + key;
    }

    /**
     * The split's kept scan results (shader_split.py DM_SPLIT_RESUME), kept across pauses, kills and reboots until the job records the split done. In the app's
     * own storage, not beside the job on shared storage: no other app can put files there for the split to read, and its syncs do not go through FUSE.
     * One folder a game; the files carry a digest of their inputs, so another job of the same game starts it over.
     */
    synchronized File splitScan(Context c) {
        return new File(c.getNoBackupFilesDir(), "split.scan/" + cacheKey());
    }

    /** The shaders step's results (Outputs.results): in the app's own storage, one folder a game */
    synchronized File results(Context c) {
        return Outputs.results(dir(), c.getNoBackupFilesDir(), cacheKey());
    }

    /** Deletes the shaders step's results, wherever results() kept them */
    synchronized void deleteResults(Context c) {
        for (File f : Outputs.resultFolders(dir(), c.getNoBackupFilesDir(), cacheKey())) deleteTree(f);
    }

    /** Deletes a folder of the job's own outputs: ondevice/ paths, and the pack the job made itself (Ondevice's Manage, asked first; never the dump or the saves) */
    static void deleteTree(File f) { Outputs.deleteTree(f); }

    /** The job the launcher shows (the last started), remembered across processes */
    static File remembered(Context c) {
        String p = Prefs.open(c, "ondevice").getString("job", null);
        return p == null ? null : new File(p);
    }

    static void remember(Context c, File jobFile) {
        Prefs.open(c, "ondevice").edit().putString("job", jobFile == null ? null : jobFile.getPath()).commit();
    }

    static File completedDir(Context c) { return new File(c.getFilesDir(), "prepare-completed"); }

    /** Keep the finished pack discoverable when the next job takes over before Home sees it. */
    static void rememberCompleted(Context c, Job job) {
        if (!("done".equals(job.state()) || job.gpuPhase()) || job.apkChanged() || !job.publishedPack()) return;
        String entry = job.created() + "\n" + job.file.getPath();
        byte[] bytes = entry.getBytes(StandardCharsets.UTF_8);
        android.util.AtomicFile receipt = new android.util.AtomicFile(
                new File(completedDir(c), java.util.UUID.nameUUIDFromBytes(bytes) + ".job"));
        FileOutputStream out = null;
        try {
            out = receipt.startWrite();
            out.write(bytes);
            receipt.finishWrite(out);
        } catch (IOException e) {
            receipt.failWrite(out);
            android.util.Log.e("nxpack", "Could not record finished Prepare", e);
        }
    }

    static Job readCompleted(File receipt) throws IOException {
        String[] entry = new String(Files.readAllBytes(receipt.toPath()), StandardCharsets.UTF_8).split("\n", 2);
        if (entry.length != 2) return null;
        File file = new File(entry[1]);
        if (!file.isFile()) return null;
        Job job = read(file);
        return Long.toString(job.created()).equals(entry[0]) ? job : null;
    }

    /** Build from the selected dump in the packer's process. Publish only a complete variant. */
    public static final class ModBuildService extends Service {
        private static final String CHANNEL = "mod-build";
        private static final int NOTE = 714;
        private Thread worker;
        private volatile boolean timedOut, runningTool;

        static Intent intent(Context c, Game g, ModsUi.ModVariant v) {
            return new Intent(c, ModBuildService.class).putExtra("title", g.titleId).putExtra("name", g.name)
                    .putExtra("dump", g.gameDir).putExtra("normal", g.packDir).putExtra("selection", v.selection);
        }

        static File log(Context c, Game g) {
            return new File(AppStorage.moddedPack(c, g).getParentFile(), "build.log");
        }

        @Override public IBinder onBind(Intent intent) { return null; }

        private Notification note(String title, String detail) {
            return new Notification.Builder(this, CHANNEL).setSmallIcon(android.R.drawable.stat_sys_download)
                    .setContentTitle(title).setContentText(detail).setStyle(new Notification.BigTextStyle().bigText(detail)).build();
        }

        @Override public int onStartCommand(Intent i, int flags, int startId) {
            if (i == null) { stopSelf(startId); return START_NOT_STICKY; }
            if (worker != null) {
                android.widget.Toast.makeText(this, Tx.s(R.string.mods_busy), android.widget.Toast.LENGTH_LONG).show();
                return START_NOT_STICKY;
            }
            Game g = new Game(i.getStringExtra("title"), i.getStringExtra("name"), i.getStringExtra("dump"), i.getStringExtra("normal"));
            NotificationManager nm = getSystemService(NotificationManager.class);
            nm.createNotificationChannel(new NotificationChannel(CHANNEL, Tx.s(R.string.mods_build), NotificationManager.IMPORTANCE_LOW));
            try { startForeground(NOTE, note(Tx.s(R.string.mods_build), g.name)); }
            catch (RuntimeException e) {
                nm.notify(NOTE + 1, note(Tx.s(R.string.prepare_could_not_prepare_name, g.name), e.toString()));
                stopSelf(startId);
                return START_NOT_STICKY;
            }
            timedOut = false;
            worker = new Thread(() -> {
                File log = log(this, g);
                String title;
                String detail;
                try {
                    Files.createDirectories(log.getParentFile().toPath());
                    Files.write(log.toPath(), new byte[0]);
                    PowerManager.WakeLock wake = getSystemService(PowerManager.class).newWakeLock(PowerManager.PARTIAL_WAKE_LOCK, "nxnative:mods");
                    if (Ondevice.gameRunning(this) || !PackLock.tryLayer()) throw new IOException(Tx.s(R.string.mods_busy));
                    try {
                        wake.acquire();
                        build(g, i.getStringExtra("selection"), log);
                    } finally {
                        if (wake.isHeld()) wake.release();
                        PackLock.endLayer();
                    }
                    title = Tx.s(R.string.prepare_name_is_ready_title, g.name);
                    detail = Tx.s(R.string.mods_play);
                } catch (Exception | UnsatisfiedLinkError e) {
                    title = Tx.s(R.string.prepare_could_not_prepare_name, g.name);
                    detail = String.valueOf(e.getMessage());
                    try {
                        Files.write(log.toPath(), ("\n" + title + "\n" + detail + "\n").getBytes(StandardCharsets.UTF_8), StandardOpenOption.APPEND);
                    } catch (IOException ignored) { }
                }
                Notification result = note(title, detail);
                getMainExecutor().execute(() -> {
                    nm.notify(NOTE + 1, result);
                    worker = null;
                    stopForeground(STOP_FOREGROUND_REMOVE);
                    stopSelf();
                });
            }, "mod-build");
            worker.start();
            return START_NOT_STICKY;
        }

        private void build(Game g, String selection, File log) throws Exception {
            File dump = new File(g.gameDir);
            Pack normal = Pack.read(new File(g.packDir));
            if (!normal.titleId.equals(g.titleId) || normal.simulated || normal.program != 0 || "fake".equals(BuildConfig.NX_PACK_ENGINE))
                throw new IOException(Tx.s(R.string.mods_need_pack));
            String problem = PackCheck.blocking(this, normal, dump);
            if (problem != null) throw new IOException(problem);
            ModsUi.ModVariant variant = new ModsUi.ModVariant(this, g, normal, ModsUi.ModVariant.enabled(this, g));
            if (!selection.equals(variant.selection)) throw new IOException(Tx.s(R.string.mods_build_first));
            File part = new File(variant.pack.getParentFile(), "building");
            Job.deleteTree(part);
            try (ParcelFileDescriptor fd = Nup.picked(dump) ? PickedNup.descriptor(this, dump) : null) {
                DumpCheck.Result r = new DumpCheck.Result();
                r.dump = dump;
                r.titleId = g.titleId;
                r.version = Long.parseLong(normal.gameVersion(dump));
                r.work = variant.pack.getParentFile();
                Job job = Job.create(r, part, true);
                job.modArgs = variant.args.toArray(new String[0]);
                job.reuseShaders(normal.dir);
                PackNative.context(this);
                File tool = new File(PackNative.repo(), "scripts/pack_android.py");
                String[] env = java.util.Arrays.asList("DM_GAME=" + g.titleId, "DM_GAMES_DIR=", "DM_GAMES_FIRST=", "DM_REWRITE_J=1",
                        "DM_PACKER_COMMIT=" + BuildConfig.NX_COMMIT, "TMPDIR=" + getCacheDir(),
                        "DM_NUP_FD=" + (fd == null ? "" : fd.getFd() + ":" + dump.getAbsolutePath())).toArray(new String[0]);
                if (timedOut || PackLock.layerStopAsked()) throw new IOException(Tx.s(R.string.mods_busy));
                int rc;
                runningTool = true;
                try { rc = PackNative.run0(tool.getPath(), job.rewriteArgs(), env, log.getPath()); }
                finally { runningTool = false; }
                if (rc != 0) {
                    String tail = ExitWatch.tail(log, 4096).trim();
                    int red = tail.lastIndexOf("[RED] ");
                    throw new IOException(red >= 0 ? tail.substring(red + 6) : tail);
                }
                Pack made = Pack.read(part);
                if (!g.titleId.equals(made.titleId) || made.unfinishedModule() != null || !BuildCheck.builds(made).equals(BuildCheck.builds(normal))
                        || !selection.equals(new ModsUi.ModVariant(this, g, normal, ModsUi.ModVariant.enabled(this, g)).selection))
                    throw new IOException(Tx.s(R.string.mods_build_first));
                if (timedOut || Ondevice.gameRunning(this)) throw new IOException(Tx.s(R.string.mods_busy));
                Files.write(new File(part, "selection").toPath(), selection.getBytes(StandardCharsets.US_ASCII));
                PackZip.swapIn(part, variant.pack);
            } finally {
                Job.deleteTree(part);
            }
        }

        @Override public void onTimeout(int startId, int type) {
            timedOut = true;
            if (runningTool) PackNative.packInterrupt();
            stopForeground(STOP_FOREGROUND_REMOVE);
            stopSelf();
        }
    }
}
