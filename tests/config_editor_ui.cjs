// Exercise the released executable against a disposable profile and INI.
const assert = require("node:assert/strict");
const fs = require("node:fs");
const os = require("node:os");
const path = require("node:path");
const {spawn} = require("node:child_process");
const {setTimeout: delay} = require("node:timers/promises");
const {chromium} = require("playwright-core");

// Three overlapping PMX triangles. The black outline shell faces away
// from us. Only the red front and the smaller two-sided green patch show.
function layeredPmx() {
    const bytes=Buffer.alloc(2048);
    let p=0;
    const u8=v=>p=bytes.writeUInt8(v,p);
    const int=v=>p=bytes.writeInt32LE(v,p);
    const float=v=>p=bytes.writeFloatLE(v,p);
    bytes.write("PMX ");p=4;float(2);
    [8,1,0,1,1,1,1,1,1].forEach(u8);
    [0,0,0,0].forEach(int);
    int(9);
    for(const z of [0,-0.1,-0.2]){
        const s=z===-0.2?0.4:1;
        for(const [x,y] of [[-s,-s],[0,s],[s,-s]]){
            [x,y,z,0,0,-1,0,0].forEach(float);
            u8(0);u8(0);float(1);
        }
    }
    int(9);
    [0,1,2,3,5,4,6,8,7].forEach(u8);
    int(0);int(3);
    for(const [r,g,b,flags] of [[1,0,0,0],[0,0,0,0],[0,1,0,1]]){
        int(0);int(0);
        [r,g,b,1,0,0,0,0,0,0,0].forEach(float);
        u8(flags);
        [0,0,0,0,0].forEach(float);
        [255,255,0,1,0].forEach(u8);
        int(0);int(3);
    }
    return bytes.subarray(0,p);
}

async function test() {
    const root = path.resolve(__dirname, "..");
    const exe = path.resolve(process.argv[2] || path.join(root, "build/release/dist/gd-arena.exe"));
    const sandbox = fs.mkdtempSync(path.join(os.tmpdir(), "gd-studio-ui-"));
    const game = path.join(sandbox,"配置 with spaces"), dir=path.join(game,"modules");
    fs.mkdirSync(dir,{recursive:true});
    const ini = path.join(dir, "gd-arena-fix.ini");
    function readIni(){
        const data=fs.readFileSync(ini);
        return data.readUInt16LE(0)===0xfeff?data.subarray(2).toString("utf16le"):data.toString("utf8");
    }
    const template = fs.readFileSync(path.join(root, "gd-arena-fix.ini"),"utf8");
    fs.writeFileSync(ini,template.replace(/^(\[outputs\]\r?\n)Enabled=1/m,"$1Enabled=0")
        .replace(/^Refresh=120$/m,"Refresh=60").replace(/^AnimationTiming=2$/m,"AnimationTiming=0")
        .replace(/^NoteSmoothing=1$/m,"NoteSmoothing=0"));
    fs.appendFileSync(ini, "\n[extra]\nuntouched=42\n");
    const profile = path.join(dir, "profile");
    const installed=path.join(game,"gd-arena.exe");
    fs.copyFileSync(exe,installed);
    const child = spawn(installed, [], {cwd:sandbox,env:{...process.env,
        WEBVIEW2_USER_DATA_FOLDER:profile, WEBVIEW2_ADDITIONAL_BROWSER_ARGUMENTS:"--remote-debugging-port=0"}});
    let browser, passed=false;
    try {
        const endpoint = path.join(profile, "EBWebView", "DevToolsActivePort");
        for (let i=0; i<160 && !fs.existsSync(endpoint); ++i) await delay(250);
        const port = fs.readFileSync(endpoint,"utf8").split(/\r?\n/)[0];
        browser = await chromium.connectOverCDP("http://127.0.0.1:" + port);
        const context = browser.contexts()[0];
        const page = context.pages()[0] || await context.waitForEvent("page");
        page.on("pageerror",error=>console.error("Studio:",error));
        page.setDefaultTimeout(8500);
        await page.waitForURL("https://studio.invalid/index.html");
        await page.emulateMedia({reducedMotion:"reduce"});
        await page.waitForFunction(() => document.getElementById("file")?.textContent.includes(".ini"));
        assert.equal(await page.locator("#file").textContent(),ini);
        assert.equal(await page.locator("#saveAs").count(),0);
        assert.equal(await page.locator("#scene canvas").count(),1);
        await page.locator("#language").selectOption("en");
        await page.locator("#instrument").selectOption("drum");
        assert(await page.locator(".drum-icon").isVisible());
        assert(await page.locator(".guitar-icon").isHidden());
        const start=page.locator("#start-game");
        assert.equal(await start.innerText(),"Start Game");
        assert.equal(await page.locator(".toolbar button").first().getAttribute("id"),"start-game");
        // Clicking the artwork itself must execute the same command as the caption.
        await start.click({position:{x:46,y:16}});
        await page.locator("#launch-error").getByText(/spice64\.exe/).waitFor();
        assert.match(await page.locator("#launch-command").innerText(),/ea3-config-dm.xml .*app-config-jd.xml .*avs-config-jd.xml -gdalayout 1 -k gd-arena-fix\.dll$/);
        assert(await page.locator("#launch-confirm").isDisabled());
        await page.locator("#launch-done").click();
        await page.locator("#instrument").selectOption("guitar");
        assert(await page.locator(".guitar-icon").isVisible());
        assert(await page.locator(".drum-icon").isHidden());
        await page.locator("#launch-options").click();
        await page.locator("#launch-mode").getByText("GuitarFreaks · Single screen").waitFor();
        await page.locator("#launch-command").getByText(/ea3-config-gf.xml .*app-config-jc.xml .*avs-config-jc.xml/).waitFor();
        const extra=page.locator('[id="launcher.extraflags"]');
        await extra.fill("-gdalayout 4");
        await page.locator("#launch-error").getByText(/Remove the cabinet/).waitFor();
        await extra.fill("");
        await page.locator("#launch-done").click();
        const marker=path.join(dir,"gd-arena-fix.profile-once");
        const capture=page.locator("#profile-once");
        const help=page.locator("#profile-help"), latest=page.locator("#profile-latest");
        assert(await latest.isHidden());
        await capture.click();
        await help.getByText(/Scheduled for the next launch/).waitFor();
        assert.equal(fs.statSync(marker).size,0);
        assert.equal(await capture.textContent(),"Cancel Request");
        await capture.click();
        await help.getByText(/Nothing is uploaded/).waitFor();
        assert(!fs.existsSync(marker));
        await capture.click();
        await help.getByText(/Scheduled/).waitFor();
        const csv="gd-arena-fix.profile-112-345.csv";
        fs.writeFileSync(path.join(dir,csv),"start_us,end_us,tid,event,a,b\n0,10000,2,Session,112,144\n0,0,0,End,0,0\n");
        fs.writeFileSync(path.join(dir,"gd-arena-fix.profile-112-346.csv"),"incomplete\n".repeat(10));
        fs.unlinkSync(marker);
        await latest.getByText(csv,{exact:true}).waitFor();
        assert.equal(await capture.textContent(),"Record Next Song");
        assert.equal(await page.locator("#profile-folder").textContent(),"Show in Folder");
        if(process.env.GD_PROFILE_SCREENSHOT)
            await page.locator("#profile-control").screenshot({path:process.env.GD_PROFILE_SCREENSHOT});
        assert(!await page.locator("#profile-control").evaluate(el=>el.scrollWidth>el.clientWidth));
        const viewer=page.locator("#profile-report"), view=page.locator("#profile-view");
        await view.click();
        await viewer.getByText(/unavailable or incomplete/).waitFor();
        await page.keyboard.press("Escape");
        await viewer.waitFor({state:"detached"});
        const recording = [
            "start_us,end_us,tid,event,a,b", "0,50000,2,Session,112,100", "0,0,0,Output,1920,1080",
            "0,0,2,Presented,0,0", "10000,10000,2,Presented,0,0", "30000,30000,2,Presented,0,0",
            "40000,40000,2,Presented,0,0", "9000,10000,2,Present,0,0", "20000,30000,2,Present,0,0",
            "39000,40000,2,Present,0,0", "10000,30000,3,Video read,0,0", "0,40000,2,Game frame,0,0",
            "0,0,1,Process CPU,1000,1000", "20000,20000,1,Process CPU,101000,101000",
            "10000,10000,1,GPU busy,5450,0", "10000,10000,1,Memory,104857600,0", "0,0,0,End,13,2"
        ].join("\n")+"\n";
        fs.writeFileSync(path.join(dir,csv),recording);
        await view.click();
        await viewer.getByText("1. Present",{exact:true}).waitFor();
        assert.match(await viewer.innerText(),/Events dropped/);
        assert.match(await viewer.innerText(),/\+9\.00 ms/);
        assert.match(await viewer.innerText(),/1 \/ 3/);
        assert.match(await viewer.innerText(),/1\.00 cores/);
        assert.match(await viewer.innerText(),/54\.5%/);
        assert.match(await viewer.innerText(),/100\.0 MiB/);
        const scrub=viewer.getByRole("slider");
        assert.equal(await scrub.getAttribute("aria-valuenow"),"2");
        await scrub.press("ArrowRight");
        assert.equal(await scrub.getAttribute("aria-valuenow"),"3");
        await viewer.getByText("Compare phase times").click();
        await viewer.getByText("Video read · Worker").waitFor();
        await viewer.getByRole("button",{name:"Done"}).click();
        await viewer.waitFor({state:"detached"});
        assert.equal(await page.evaluate(async () => (await fetch("/__profile/gd-arena-fix.profile-112-346.csv")).status),404);
        const analysis=await page.evaluate(async text => {
            const {analyzeCapture}=await import("./profile-analysis.js");
            const compare=analyzeCapture(text.replace("20000,30000,2,Present","5000,35000,2,Present"));
            const noLate=analyzeCapture(text.replace(",112,100",",112,60"));
            const allLate=analyzeCapture(text.replace(",112,100",",112,240"));
            let rejected=0;
            for (const bad of [text.replace("End,13","End,12"),text.replace("Session","Other"),text.replace("10000,2,Presented","9000,2,Presented")]) {
                try {analyzeCapture(bad);} catch {++rejected;}
            }
            return [compare.leads[0].onTime,compare.leads[0].delayed,compare.leads.length,noLate.late,
                    noLate.leads.length,allLate.late,allLate.leads.length,rejected];
        },recording);
        assert.deepEqual(analysis,[6,20,1,0,0,3,0,3]);
        for(const [locale,title] of [["zh-CN","游戏性能分析"],["zh-TW","遊戲效能分析"]]) {
            await page.locator("#language").selectOption(locale);
            await view.click();
            await viewer.locator(".pr-plot").waitFor();
            assert.equal(await viewer.locator("h2").textContent(),title);
            await page.keyboard.press("Escape");
            await viewer.waitFor({state:"detached"});
        }
        await page.locator("#language").selectOption("en");
        if (process.env.GD_PROFILE_CAPTURE) {
            fs.copyFileSync(process.env.GD_PROFILE_CAPTURE,path.join(dir,csv));
            await view.click();
            await viewer.locator(".pr-plot").waitFor();
            assert(!await viewer.evaluate(el=>el.scrollWidth>el.clientWidth));
            if(process.env.GD_REPORT_SCREENSHOT) await viewer.screenshot({path:process.env.GD_REPORT_SCREENSHOT});
            await page.keyboard.press("Escape");
            await viewer.waitFor({state:"detached"});
        }
        console.log("PASS: gameplay recording, local report, interval comparisons, keyboard navigation and languages");
        const report=page.locator("#report");
        await page.getByRole("button",{name:"Display diagnostics"}).click();
        await report.getByText("log.txt · File not found or unreadable",{exact:true}).waitFor();
        const spiceFile=path.join(dir,"log.txt"), pluginFile=path.join(dir,"gd-arena-fix.log");
        // Place the newer launch between the normal head and tail samples of an appended log.
        const padding = "ordinary log line\n".repeat(260000);
        fs.writeFileSync(spiceFile, "[2025/03/01 11:00:00] I:launcher: SpiceTools Bootstrap (x64) (spice2x)\nI:launcher: arguments:\n  -w\n" + padding +
            "[2025/03/01 12:00:00] I:launcher: SpiceTools Bootstrap (x64) (spice2x)\nI:launcher: arguments:\n" +
            "  -gdalayout 4\n  -gdalayout 1\n  -graphics-force-refresh 60\n  -graphics-force-refresh 144\n  -vsyncbuffer 3\n  -overlaydisable\n" +
            "  -k \"C:\\private-test-value\\GD-ARENA-FIX.DLL\"\n  -apipass private-test-value\n  -forceres private-test-value\n" +
            "W:launcher: multiple values for -gdalayout, command line args take precedence: 4\n" +
            "W:launcher: multiple values for -graphics-force-refresh, spicecfg values take precedence: 60\n" +
            "I:gitadora: arena model: four-window mode\nI:launcher: loading hook DLL gd-arena-fix.dll\n  -nod3d9devhook\n" + padding);
        fs.writeFileSync(pluginFile,"[3] Present callbacks 120.00 Hz; output ready 600/600; max gap 9 ms\n");
        await page.locator("#rerun").click();
        await report.getByText("Forced refresh · 60 Hz",{exact:true}).waitFor();
        assert.match(await report.innerText(),/Estimated ready-frame rate · 120\.00 FPS/);
        assert.match(await report.innerText(),/Arena layout · four-window/);
        assert.match(await report.innerText(),/Current NVIDIA driver profile/);
        const options = await report.innerText();
        assert.match(options,/-gdalayout 4 · Command line overrides SpiceCfg/);
        assert.match(options,/-graphics-force-refresh 60 · SpiceCfg overrides the command line/);
        assert.match(options,/-k gd-arena-fix\.dll/);
        assert.match(options,/F12 for FPS/);
        assert.match(options,/triple buffering/);
        assert.doesNotMatch(options,/private-test-value|-apipass|-forceres|-nod3d9devhook|Launch options · -w\b|-gdalayout 1/);
        fs.appendFileSync(pluginFile,"[4] Present callbacks 120.00 Hz; output ready 250/600; max gap 9 ms\n");
        await page.locator("#rerun").click();
        await report.getByText("Estimated ready-frame rate · 50.00 FPS",{exact:true}).waitFor();
        assert.match(await report.innerText(), /below the currently saved rate of 60 Hz/);
        fs.appendFileSync(pluginFile,"[5] Source; requested output 1920x1080 @ 144 Hz\n[6] Present callbacks 144.00 Hz; output ready 450/600\n");
        await page.locator("#rerun").click();
        await report.getByText("Estimated ready-frame rate · 108.00 FPS",{exact:true}).waitFor();
        assert.match(await report.innerText(), /below the game's logged request of 144 Hz/);
        assert.match(await report.innerText(), /launcher forced a lower refresh rate/);
        fs.utimesSync(pluginFile,new Date(2024,0,1),new Date(2024,0,1));
        await page.locator("#rerun").click();
        await report.getByText(/predates this spice2x launch/).waitFor();
        assert.doesNotMatch(await report.innerText(),/250 \/ 600/);
        fs.appendFileSync(spiceFile,"I:debughook: Present callbacks 121.00 Hz; output ready 605/605; max gap 8 ms\n");
        await page.locator("#rerun").click();
        await report.getByText("Present callbacks · 121.00 Hz",{exact:true}).waitFor();
        await page.locator("#dismiss-diagnosis").click();
        // Interpretation also works with missing host data and mixed monitor rates.
        const cases = await page.evaluate(async () => {
            const {buildDiagnosticReport} = await import("./diagnostic-report.js");
            const {diagnosticText} = await import("./diagnostics-i18n.js");
            const reportText = (facts, locale = "en") => buildDiagnosticReport(facts,
                (key, values) => diagnosticText(locale, key, values), key => key).map(line => line.value).join("\n");
            const sample = {callback:"59.94", ready:"60", frames:"60"};
            const routes = {enabled:"1", target:"240", cap:"90", vsync:"1/2",
                "route.main.device":"DISPLAY1", "route.main.connected":"1", "route.main.mode":"exclusive", "route.main.hz":"240",
                "route.touch.device":"DISPLAY2", "route.touch.connected":"1", "route.touch.mode":"borderless", "route.touch.desktop":"90"};
            return {unknown:reportText(sample), fractional:reportText({...sample, requested:"60"}),
                routes:reportText(routes), localized:["zh-CN","zh-TW"].map(locale => reportText(routes, locale)),
                layouts:[
                    {customRouting:"0", layout:"single-window"},
                    {layout:"single-window", "flag.gdalayout":"4"},
                    {layout:"four-window", "flag.gdalayout":"1"},
                    {"flag.gdalayout":"2"}, {"flag.gdaonewindow":""}, {},
                    {enabled:"0", layout:"single-window"},
                ].map(facts => reportText({enabled:"1", customRouting:"1", spiceFile:"log.txt", ...facts}))};
        });
        assert.match(cases.unknown, /59\.94 FPS/);
        assert.doesNotMatch(cases.unknown, /below|120/);
        assert.doesNotMatch(cases.fractional, /below/);
        assert.match(cases.routes, /main · DISPLAY1 · exclusive · 240 Hz/);
        assert.match(cases.routes, /touch · DISPLAY2 · borderless · Desktop refresh · 90 Hz/);
        assert.match(cases.routes, /driver frame limit is below the saved game rate of 240 Hz/);
        assert.match(cases.layouts[0], /ownerSpice/);
        assert.doesNotMatch(cases.layouts[0], /require -gdalayout 4/);
        assert.match(cases.layouts[1], /indicates -gdalayout 1.*require -gdalayout 4.*automatically/);
        assert.doesNotMatch(cases.layouts[2], /require -gdalayout 4/);
        assert.match(cases.layouts[3], /indicates -gdalayout 2/);
        assert.match(cases.layouts[4], /indicates -gdalayout 1/);
        assert.match(cases.layouts[5], /does not identify the layout/);
        assert.doesNotMatch(cases.layouts[6], /require -gdalayout 4/);
        for (const localized of cases.localized) {
            assert.match(localized, /240 Hz/);
            assert.doesNotMatch(localized, /\{rate\}|undefined|driver frame limit/);
        }
        const field = id => page.locator('[id="' + id + '"]');
        assert.equal(await field("outputs.enabled").count(),0);
        assert.equal(await field("outputs.customrouting").count(),0);
        assert.equal(await page.locator(".monitors").count(),0);
        assert.equal(await page.locator("#identify").count(),0);
        assert.equal(await page.locator("#inventory").count(),0);
        assert.equal(await page.locator("#pick-main small").textContent(),"Enabled");
        assert.equal(await page.locator("#pick-left small").textContent(),"Disabled");
        assert.equal(await page.locator("#launch-options").innerText(),"Launch Options");
        await page.locator("#pick-main").click();
        assert.equal(await page.locator(".monitors").count(),1);
        assert(await field("output.main.monitor").isEnabled());
        await field("output.main.mode").selectOption("borderless");
        await page.waitForFunction(()=>document.getElementById("notice").textContent.startsWith("Saved."));
        assert.match(readIni(),/\[outputs\]\s+Enabled=1\s+CustomRouting=1/);
        await page.locator("#launch-options").click();
        await page.locator("#launch-command").getByText(/-gdalayout 4 -k gd-arena-fix.dll$/).waitFor();
        assert.equal(await page.locator("#launch-mode").innerText(),"GuitarFreaks · Custom outputs");
        await page.locator("#launch-done").click();
        await page.keyboard.press("Control+z");
        assert.equal(await field("output.main.mode").inputValue(),"exclusive");
        await page.locator("#redo").click();
        assert.equal(await field("output.main.mode").inputValue(),"borderless");
        await page.locator("#undo").click();
        await page.waitForFunction(()=>document.getElementById("notice").textContent.startsWith("Saved."));
        assert.match(readIni(),/\[outputs\]\s+Enabled=1\s+CustomRouting=0/);
        assert.equal(fs.readdirSync(dir).filter(name=>name.includes(".bak-")).length,0);
        assert.equal(await field("display.refresh").inputValue(),"60");
        await field("display.refresh").selectOption("120");
        await field("display.animationtiming").selectOption("2");
        await field("display.notesmoothing").check();
        assert.equal(await start.innerText(),"Save & Start");
        await page.locator("#reload").click();
        assert(await page.locator("#discard").isVisible());
        await page.keyboard.press("Escape");
        await page.waitForFunction(()=>document.getElementById("notice").textContent.startsWith("Saved."));
        const rendering=page.getByRole("region",{name:"Game rendering",exact:true});
        assert(await rendering.evaluate(section=>section===section.parentElement.firstElementChild));
        for(const id of ["display.width","display.refresh","display.animationtiming","display.notesmoothing"]){
            assert(await rendering.locator('[id="'+id+'"]').isVisible());
        }
        assert(await page.locator('[id="display.refresh"]').isEnabled());
        await page.locator("#close").click();
        assert.equal(await page.locator("#leaders polyline[points]").count(),4);
        await page.locator("#pick-touch").click();
        assert.equal(await page.locator("#panel-title").textContent(),"Touch panel");
        await page.locator("#next-output").click();
        assert.equal(await page.locator("#panel-title").textContent(),"Center monitor");
        await page.locator("#previous-output").click();
        assert.equal(await page.locator("#panel-title").textContent(),"Touch panel");
        await page.locator("#close").click();
        assert(await page.locator("#pick-touch").evaluate(button=>button===document.activeElement));
        await page.waitForTimeout(600);
        const center=await page.locator("#leaders circle").first().boundingBox();
        await page.mouse.click(center.x+center.width/2,center.y+center.height/2);
        assert.equal(await page.locator("#panel-title").textContent(),"Center monitor");
        await page.locator("#close").click();
        const lead=page.locator("#leaders polyline").first();
        const front=await lead.getAttribute("points");
        await page.locator("#scene canvas").focus();
        await page.keyboard.press("ArrowLeft");
        assert.notEqual(await lead.getAttribute("points"),front);
        await page.locator("#reset").click();
        const canvas=await page.locator("#scene canvas").boundingBox();
        const fromX=canvas.x+canvas.width/2, fromY=canvas.y+canvas.height/2;
        await page.mouse.move(fromX,fromY);
        await page.mouse.down();
        await page.mouse.move(fromX+60,fromY,{steps:4});
        await page.mouse.up();
        assert.notEqual(await lead.getAttribute("points"),front);
        await page.locator("#reset").click();
        if(process.argv.includes("--screenshots")){
            const output=path.join(root,"docs","images");
            fs.mkdirSync(output,{recursive:true});
            for(const role of ["left","right","touch"]){
                await page.locator("#pick-"+role).click();
                await field("output."+role+".mode").selectOption("borderless");
                await page.getByLabel("Enable this output").check();
                await page.locator("#close").click();
            }
            const capture=await context.newCDPSession(page);
            await capture.send("Emulation.setDeviceMetricsOverride",{width:1550,height:800,deviceScaleFactor:1,mobile:false});
            for(const model of ["drum","guitar"]){
                await page.locator("#instrument").selectOption(model);
                if(model==="guitar"){
                    await page.locator("#pick-touch").click();
                    await page.getByLabel("Enable this output").uncheck();
                    await page.locator("#close").click();
                }
                await page.locator("#tab-general").focus();
                await page.mouse.move(0,0);
                await page.waitForFunction(()=>performance.getEntriesByType("resource").filter(r=>r.name.endsWith(".webp")).length>=5);
                await page.waitForTimeout(800);
                await page.locator("main").screenshot({scale:"css",path:path.join(output,model==="drum"?"drummania.png":"guitarfreaks.png")});
            }
            await capture.send("Emulation.clearDeviceMetricsOverride");
            await capture.detach();
            for(const role of ["left","right","touch"]){
                await page.locator("#pick-"+role).click();
                await page.getByLabel("Enable this output").uncheck();
                await field("output."+role+".mode").selectOption("exclusive");
                await page.locator("#close").click();
            }
            await page.locator("#save").click();
            await page.waitForFunction(()=>document.getElementById("notice").textContent.startsWith("Saved."));
        }
        await page.reload();
        await page.waitForFunction(()=>document.getElementById("file").textContent.includes(".ini"));
        const metrics = await context.newCDPSession(page);
        for (const [width,height] of [[1920,1080],[1440,900],[1280,720],[1280,620],[1024,560]]) {
            await metrics.send("Emulation.setDeviceMetricsOverride",{width,height,deviceScaleFactor:1,mobile:false});
            const overflow = await page.evaluate(() => {
                const sheet = document.getElementById("sheet");
                const language = document.getElementById("language");
                const issues = [];
                const fields=document.getElementById("fields");
                if(sheet.clientWidth>400 || sheet.clientWidth>innerWidth/3)
                    issues.push({panelWidth:sheet.clientWidth,windowWidth:innerWidth});
                for (const locale of ["en","zh-CN","zh-TW"]) {
                    language.value = locale;
                    language.dispatchEvent(new Event("change"));
                    const toolbar=document.querySelector(".toolbar");
                    const play=document.querySelector("#start-game svg").getBoundingClientRect();
                    if(toolbar.offsetHeight!==56 || play.width!==32 || play.height!==32 ||
                       document.getElementById("start-game").offsetWidth<88)
                        issues.push({locale,layout:"unexpected launch toolbar size"});
                    for(const item of toolbar.querySelectorAll("select,button")){
                        if(item.scrollWidth>item.clientWidth+1 || item.scrollHeight>item.clientHeight+1)
                            issues.push({locale,layout:"clipped toolbar command",id:item.id});
                    }
                    for (const role of ["general","appearance","patches","keyboard","characters","main","left","right","touch"]) {
                        (document.getElementById("pick-"+role)||document.getElementById("tab-"+role)).click();
                        for(const tab of sheet.querySelectorAll("#studio-tabs button")){
                            if(tab.offsetWidth && tab.scrollWidth>tab.clientWidth+1)
                                issues.push({locale,role,clipped:tab.id});
                        }
                        const controls=[...sheet.querySelectorAll("#fields .grid > label")];
                        if(controls.some((control,i)=>i && control.offsetTop < controls[i-1].offsetTop+controls[i-1].offsetHeight-1))
                            issues.push({locale,role,layout:"overlapping setting rows"});
                        sheet.querySelectorAll("details").forEach(section => section.open = true);
                        // Only the fields scroll. Navigation and file commands stay in view.
                        fields.scrollTop=fields.scrollHeight;
                        const save=document.getElementById("save").getBoundingClientRect();
                        if (sheet.scrollHeight > sheet.clientHeight+1 || sheet.scrollWidth > sheet.clientWidth+1 ||
                            fields.scrollWidth > fields.clientWidth+1 || save.bottom>innerHeight || !save.width ||
                            save.right>innerWidth || fields.getBoundingClientRect().bottom>save.top ||
                            document.documentElement.scrollWidth>innerWidth)
                            issues.push({locale,role,needed:fields.scrollWidth,available:fields.clientWidth});
                    }
                    document.getElementById("close").click();
                }
                return issues;
            });
            assert.deepEqual(overflow,[],`Expanded panel does not fit at ${width}×${height}: ${JSON.stringify(overflow)}`);
        }
        await metrics.send("Emulation.clearDeviceMetricsOverride");
        await metrics.detach();
        await page.locator("#language").selectOption("zh-CN");
        assert.equal(await page.locator("#panel-title").textContent(),"设置");
        const bounds = await page.locator("#scene").boundingBox();
        assert((await page.locator("#sheet").boundingBox()).x >= bounds.x + bounds.width - 1);
        assert(await page.locator("#save-panel").isVisible());
        assert.equal(await field("outputs.enabled").count(),0);
        await page.locator("#language").selectOption("en");
        await page.locator("#tab-appearance").click();
        assert(await page.locator("#appearance-preview").isVisible());
        assert(await page.locator("#scene").isHidden());
        const song=field("backgrounds.songselect"), beforeInvalid=readIni();
        await song.fill("missing");
        await page.waitForFunction(()=>document.getElementById("notice").textContent.includes("existing image"));
        assert(await song.evaluate(el=>el===document.activeElement));
        assert.equal(readIni(),beforeInvalid);
        await song.fill("");
        await page.waitForFunction(()=>document.getElementById("notice").textContent.startsWith("Saved."));
        // Optional real MP4 fixtures exercise the native metadata reader.
        if(process.env.GD_TEST_VIDEO_DIR){
            const clip=name=>path.resolve(process.env.GD_TEST_VIDEO_DIR,name);
            const hint=field("backgrounds.songselect-hint");
            const av1=clip("Gameplay.mp4");
            await song.fill(av1);
            await hint.waitFor({state:"visible"});
            assert.match(await hint.textContent(),/GTX 10.*AV1.*H\.264/);
            assert.equal(await song.inputValue(),av1);
            await page.waitForFunction(()=>document.getElementById("notice").textContent.startsWith("Saved."));
            assert(readIni().includes("SongSelect="+av1));
            await page.locator("#language").selectOption("zh-TW");
            await hint.waitFor({state:"visible"});
            assert.match(await hint.textContent(),/AV1.*H\.264/);
            await page.locator("#language").selectOption("en");
            for(const file of ["Gameplay-h264.mp4","ScoreResult.mp4"]){
                await song.fill(clip(file));
                await delay(800);
                assert(await hint.isHidden());
            }
            await song.fill(av1);
            await hint.waitFor({state:"visible"});
            await song.fill("");
            assert(await hint.isHidden());
            await page.waitForFunction(()=>document.getElementById("notice").textContent.startsWith("Saved."));
            console.log("PASS: AV1 hint, autosave, language, quiet H.264 and HEVC, reset");
        }
        assert.equal(await field("display.faststartup").count(),0);
        await page.locator("#tab-general").focus();
        await page.keyboard.press("ArrowRight");
        assert.equal(await page.locator("#tab-appearance").getAttribute("aria-pressed"),"true");
        await page.keyboard.press("ArrowRight");
        assert.equal(await page.locator("#tab-patches").getAttribute("aria-pressed"),"true");
        assert.equal(await page.locator("#fields input[type=checkbox]").count(),7);
        assert(!await field("display.handsync").isChecked());
        assert.equal(await field("display.handsyncms").inputValue(),"100");
        assert(!await field("outputs.forceresultlive2d").isChecked());
        assert(!await field("display.autoplay").isChecked());
        assert(!await field("display.keyboardnavigation").isChecked());
        fs.appendFileSync(ini,"\n; external edit\n");
        const external=readIni();
        await field("display.faststartup").check();
        await page.waitForFunction(()=>document.getElementById("notice").textContent.includes("changed on disk"));
        assert.equal(readIni(),external);
        await page.locator("#reload").click();
        await page.locator("#discard-confirm").click();
        await page.waitForFunction(()=>!document.getElementById("display.faststartup").checked);
        await page.locator("#language").selectOption("zh-CN");
        assert(!await field("display.faststartup").isChecked());
        await field("display.faststartup").check();
        assert(!await field("display.fastlogin").isChecked());
        await field("display.fastlogin").check();
        assert(!await field("display.experimentalguitar2p").isChecked());
        await field("display.experimentalguitar2p").check();
        await field("display.handsync").check();
        await field("display.handsyncms").fill("45");
        await field("outputs.forceresultlive2d").check();
        await field("display.autoplay").check();
        assert.match(await start.innerText(),/自动演奏/);
        await page.locator("#undo").click();
        assert(!await field("display.autoplay").isChecked());
        await page.locator("#redo").click();
        assert(await field("display.autoplay").isChecked());
        await page.locator("#tab-appearance").click();
        assert(await page.locator("#appearance-preview").isVisible());
        assert(await page.locator("#scene").isHidden());
        const background=path.join(root,"src/config_editor/ui/textures/result.png");
        const charts=["Basic","Advanced","Extreme","Master","RookieBasic","RookieAdvanced"];
        const selector=page.locator("#background-difficulty");
        for (const scene of ["songselect","gameplay","scoreresult",...charts.map(k=>"gameplay"+k.toLowerCase())]) {
            if(scene.startsWith("gameplay"))await selector.selectOption(scene);
            const input=field("backgrounds."+scene);
            assert(await input.isVisible());
            assert.equal(await input.inputValue(),"");
            await input.fill(background);
            await page.waitForFunction(id=>document.getElementById("app-bg-img").src.includes("/__preview/"+id), "backgrounds."+scene);
            const reset=input.locator("..").locator("button").last();
            await reset.click();
            assert.equal(await input.inputValue(),"");
            assert(await reset.isDisabled());
            await input.fill(background);
            await page.waitForFunction(id=>document.getElementById("app-bg-img").src.includes("/__preview/"+id), "backgrounds."+scene);
        }
        await selector.selectOption("gameplay");
        assert.equal(await field("backgrounds.gameplay").inputValue(),background);
        assert.equal(await page.locator("#appearance-inst-tabs").count(),0);
        assert.equal(await page.locator("#shutter-slot").count(),0);
        assert.equal(await page.locator("#note-instrument").count(),0);
        await page.locator("#instrument").selectOption("guitar");
        assert.equal(await page.locator("#appearance-stage").getAttribute("data-inst"),"guitar");
        assert.equal(await page.locator("#app-notes .app-note").count(),6);
        assert(await field("shutters.guitarhidden").isVisible());
        assert(await field("shutters.guitarsudden").isVisible());
        assert.equal(await page.locator('#notes input[id^="notes.guitar"]').count(),6);
        assert.equal(await page.locator('[id^="shutters.drum"], [id^="notes.drum"]').count(),0);
        const sharedDetails=page.locator('#shutters details[data-group="shutter-shared"]');
        assert.equal(await sharedDetails.locator("input").count(),4);
        for(const id of ["shutters.guitar","shutters.hidden","shutters.sudden","shutters.board"])
            assert.equal(await sharedDetails.locator('[id="'+id+'"]').count(),1);
        assert(!(await sharedDetails.evaluate(d=>d.open)));
        await sharedDetails.locator("summary").click();
        assert(await sharedDetails.evaluate(d=>d.open));
        for(const id of ["shutters.guitar","shutters.hidden","shutters.sudden","shutters.board"])
            assert(await field(id).isVisible());
        const shutterInp=field("shutters.guitarhidden");
        await shutterInp.fill(background);
        await page.waitForFunction(()=>document.querySelector("#app-hidden img")?.getAttribute("src")?.includes("/__preview/shutters.guitarhidden"));
        assert(await page.locator("#app-hidden img").isVisible());
        await page.locator("#show-shutters").uncheck();
        assert(await page.locator("#app-hidden").isHidden());
        await page.locator("#show-shutters").check();
        assert(await page.locator("#app-hidden").isVisible());
        await page.locator("#shutter-depth").evaluate(el=>{ el.value="35"; el.dispatchEvent(new Event("input")); });
        assert.equal(await page.locator("#shutter-depth-value").textContent(),"35%");
        assert.equal(await page.locator("#app-sudden").evaluate(el=>el.style.height),"35%");
        await shutterInp.locator("..").locator("button").last().click();
        assert.equal(await shutterInp.inputValue(),"");
        const noteInp=field("notes.guitarred");
        await noteInp.fill(background);
        await page.waitForFunction(()=>document.querySelector('#app-notes [data-note-key="guitarred"] img')?.getAttribute("src")?.includes("/__preview/notes.guitarred"));
        await page.locator('#app-notes [data-note-key="guitarred"] img').waitFor({state:"visible"});
        await noteInp.locator("..").locator("button").last().click();
        assert.equal(await page.locator('#app-notes [data-note-key="guitarred"] img').count(),0);
        await page.locator("#instrument").selectOption("drum");
        assert.equal(await page.locator("#appearance-stage").getAttribute("data-inst"),"drum");
        assert.equal(await page.locator("#app-notes .app-note").count(),9);
        assert(await field("shutters.drumhidden").isVisible());
        assert(await field("shutters.drumsudden").isVisible());
        assert.equal(await page.locator('#notes input[id^="notes.drum"]').count(),9);
        assert.equal(await page.locator('[id^="shutters.guitar"], [id^="notes.guitar"]').count(),0);
        assert(await sharedDetails.evaluate(d=>d.open));
        for(const id of ["shutters.drum","shutters.hidden","shutters.sudden","shutters.board"])
            assert(await field(id).isVisible());
        const basePh=await field("shutters.drumhidden").getAttribute("placeholder");
        await field("shutters.board").fill(background);
        assert.notEqual(await field("shutters.drumhidden").getAttribute("placeholder"),basePh);
        assert.match(await sharedDetails.locator("summary").textContent(),/•$/);
        await field("shutters.board").locator("..").locator("button").last().click();
        assert.equal(await field("shutters.drumhidden").getAttribute("placeholder"),basePh);
        await sharedDetails.locator("summary").click();
        assert(!(await sharedDetails.evaluate(d=>d.open)));
        await page.locator("#tab-characters").click();
        assert.equal(await page.locator(".model-card").count(),3);
        assert(await page.locator("#scene").isHidden());
        assert(await page.locator("#score").isVisible());
        await page.locator("#show-rank").uncheck();
        assert(await page.locator("#score-rank").isHidden());
        await page.locator("#show-rank").check();
        assert(await field("characters.autofit").isChecked());
        await field("characters.autofit").uncheck();
        if (process.env.GD_CHARACTER_SCREENSHOT)
            await page.locator("#sheet").screenshot({path:process.env.GD_CHARACTER_SCREENSHOT});
        const pmx=path.join(dir,"model test.pmx");
        fs.writeFileSync(pmx,layeredPmx());
        await field("characters.rio").fill(pmx);
        assert.match(await page.locator(".model-card").first().textContent(),/PMX/);
        const portrait=page.locator("#portrait-image");
        await portrait.waitFor({state:"visible",timeout:5000});
        assert.deepEqual(await portrait.evaluate(img=>{
            const canvas=document.createElement("canvas");
            canvas.width=img.naturalWidth;canvas.height=img.naturalHeight;
            const ctx=canvas.getContext("2d");
            ctx.drawImage(img,0,0);
            const data=ctx.getImageData(0,0,canvas.width,canvas.height).data;
            const colors=new Set();
            for(let n=0;n<data.length;n+=4)if(data[n+3])colors.add((data[n]<<16)|(data[n+1]<<8)|data[n+2]);
            return [...colors].sort((a,b)=>a-b);
        }),[0x00ff00,0xff0000]);
        const score=await page.locator("#score").boundingBox();
        const frame=await page.locator("#frame").boundingBox();
        const unit=score.width/1280;
        assert(Math.abs(frame.width/unit-540)<1 && Math.abs(frame.height/unit-960)<1);
        assert(Math.abs((frame.x-score.x)/unit+10)<1 && Math.abs((frame.y-score.y)/unit+45)<1);
        // A diagonal drag changes both axes but takes one undo.
        const x=frame.x+frame.width/2,y=frame.y+frame.height/2;
        await page.mouse.move(x,y);
        await page.mouse.down();
        await page.mouse.move(x+24,y+30,{steps:4});
        await page.mouse.up();
        assert(Number(await field("characters.riox").inputValue())>0);
        assert(Number(await field("characters.rioy").inputValue())>0);
        await page.locator("#undo").click();
        assert.equal(await field("characters.riox").inputValue(),"0");
        assert.equal(await field("characters.rioy").inputValue(),"0");
        await field("characters.rioscale").fill("180");
        await field("characters.riox").fill("8");
        await field("characters.rioy").fill("-12");
        const placed=await portrait.boundingBox();
        assert(Math.abs(placed.height/frame.height-1.8)<0.001);
        assert(Math.abs((placed.x+placed.width/2-frame.x)/frame.width-0.58)<0.001);
        assert(Math.abs((placed.y+placed.height/2-frame.y)/frame.height-0.38)<0.001);
        await field("characters.rioscale").fill("140");
        await page.locator("#placement-reset").click();
        assert.equal(await field("characters.rioscale").inputValue(),"100");
        await page.locator(".model-card").first().locator("button").first().click();
        assert.equal(await field("characters.rio").inputValue(),"");
        await field("characters.kyoka").fill(pmx);
        await field("characters.kyokax").fill("-20");
        await page.locator("#slot-tabs button").first().click();
        assert.equal(await field("characters.riox").inputValue(),"0");
        await page.locator("#slot-tabs button").nth(1).click();
        assert.equal(await field("characters.kyokax").inputValue(),"-20");
        await page.locator("#tab-keyboard").click();
        await page.locator("#instrument").selectOption("drum");
        assert.match(await page.locator("#fields").innerText(), /双踩底鼓踏板/);
        await page.locator("#instrument").selectOption("guitar");
        assert.match(await page.locator("#fields").innerText(), /按紫键/);
        assert(await page.locator("#scene").isVisible());
        assert.equal(await page.locator(".binding-row").count(),10);
        assert.deepEqual(await page.locator("#fields h2 ~ .binding-row label").evaluateAll(labels=>labels.map(l=>l.htmlFor)),
            ["display.premiumexit","display.keyrestart","display.keyendsong"]);
        assert.equal(await field("display.keyboardnavigation").count(),0);
        await page.locator("#navigation-settings").click();
        assert(await field("display.keyboardnavigation").evaluate(e=>e===document.activeElement));
        await field("display.keyboardnavigation").check();
        await page.locator("#tab-keyboard").click();
        await page.locator(".binding-row").first().locator("button").last().click();
        await page.locator("#restoreKeys").click();
        assert.equal(await field("display.keyleft").textContent(),"Left");
        const settings=field("display.keyvolume");
        assert.equal(await settings.textContent(),"V");
        await settings.click();
        await page.keyboard.press("h");
        assert(await page.locator("#binding-feedback").isVisible());
        await settings.click();
        await page.keyboard.press("F8");
        assert.equal(await settings.textContent(),"F8");
        assert(!(await page.locator("#binding-feedback").isVisible()));
        const restart=field("display.keyrestart");
        await restart.click();
        await page.keyboard.down("w");
        await page.keyboard.press("x");
        await page.keyboard.up("w");
        assert.equal(await restart.textContent(),"W+X");
        await restart.click();
        await page.keyboard.press("Escape");
        assert.equal(await restart.textContent(),"W+X");
        await page.locator("#tab-general").click();
        await page.locator("#pick-main").focus();
        await page.keyboard.press("Enter");
        assert(await field("display.width").isVisible());
        assert.equal(await field("display.refresh").inputValue(),"120");
        assert.equal(await field("display.animationtiming").inputValue(),"2");
        assert(await field("display.notesmoothing").isChecked());
        const rates = ["60","90","120","144","160","240","360"];
        assert.deepEqual(await field("display.refresh").locator("option").evaluateAll(opts=>opts.map(o=>o.value)),rates);
        await field("display.refresh").selectOption("160");
        const filtered=await page.evaluate(async()=>{
            const {outputRates}=await import("./settings-view.js");
            const devices=[{primary:true,id:"a",device:"m1",width:3840,height:2160,hz:60,
                modes:[[3840,2160,60],[1920,1080,120],[1920,1080,60],[1920,1080,120]]},
                {id:"b",device:"m2",width:1200,height:1920,hz:75,modes:[[1200,1920,75]]}];
            const read=(monitor,width=0,height=0)=>outputRates(devices,{monitor,width,height},"").rates;
            return [read("primary"),read("a",1920,1080),read("M2")];
        });
        assert.deepEqual(filtered,[[60],[60,120],[75]]);
        await page.getByLabel("使用桌面刷新率").uncheck();
        const selectedRate=await field("output.main.refresh").inputValue();
        assert(Number(selectedRate)>0);
        await page.locator("#language").selectOption("zh-TW");
        assert(await page.locator("#save").isVisible());
        await page.locator("#close").click();
        assert.equal(await page.locator("#panel-title").textContent(),"設定");
        await page.locator("#save").click();
        await page.waitForFunction(()=>document.getElementById("notice").textContent.includes("已儲存"));
        const result = readIni();
        assert.match(result,/KeyboardNavigation=1/);
        assert.match(result,/KeyVolume=F8/);
        assert.match(result,/FastLogin=1/);
        assert.match(result,/ExperimentalGuitar2P=1/);
        assert.match(result,/HandSync=1/);
        assert.match(result,/HandSyncMs=45/);
        assert.match(result,/ForceResultLive2D=1/);
        assert.match(result,/AutoPlay=1/);
        assert.match(result,/FastStartup=1/);
        for(const key of ["SongSelect","Gameplay","ScoreResult",...charts.map(k=>"Gameplay"+k)])
            assert(result.includes(key+"="+background));
        assert(result.includes("Kyoka="+pmx));
        assert.match(result,/KyokaX=-20/);
        assert.match(result,/AutoFit=0/);
        assert.match(result,/KeyRestart=W\+X/);
        assert.match(result,/Refresh=160/);
        assert.match(result,/AnimationTiming=2/);
        assert.match(result,/NoteSmoothing=1/);
        assert(result.split("[output.main]").pop().split("[output.left]")[0].includes("Refresh="+selectedRate));
        assert.match(result,/untouched=42/);
        assert(!fs.readdirSync(dir).some(name=>name.includes(".bak-")));
        await page.getByText("重新載入檔案",{exact:true}).click();
        await page.waitForFunction(()=>!document.getElementById("reload").disabled);
        await page.locator("#language").selectOption("en");
        await page.locator("#tab-patches").click();
        assert(await field("display.autoplay").isChecked());
        assert(await field("display.handsync").isChecked());
        assert.equal(await field("display.handsyncms").inputValue(),"45");
        assert.equal(await start.innerText(),"Start Autoplay");
        if(process.env.GD_PATCHES_SCREENSHOT)
            await page.locator("#sheet").screenshot({path:process.env.GD_PATCHES_SCREENSHOT});
        await field("display.autoplay").uncheck();
        assert.equal(await start.innerText(),"Save & Start");
        assert(await field("display.faststartup").isChecked());
        await field("display.faststartup").uncheck();
        assert(await field("display.fastlogin").isChecked());
        await page.locator("#save").click();
        await page.waitForFunction(()=>document.getElementById("notice").textContent.startsWith("Saved."));
        assert.match(readIni(),/\[outputs\]\s+Enabled=1\s+CustomRouting=1/);
        assert.match(readIni(),/FastStartup=0/);
        assert.match(readIni(),/AutoPlay=0/);
        await field("display.faststartup").check();
        await page.locator("#save").click();
        await page.waitForFunction(()=>document.getElementById("notice").textContent.startsWith("Saved."));
        await page.locator("#pick-left").focus();
        await page.keyboard.press("Enter");
        assert(await field("outputs.forceresultlive2d").isChecked());
        assert(!await field("output.left.enabled").isChecked());
        await page.getByLabel("Enable this output").check();
        assert(await field("output.left.renderlive2d").isVisible());
        assert.equal(await field("outputs.forceresultlive2d").count(),0);
        await page.keyboard.press("Escape");
        await page.locator("#save").click();
        await page.waitForFunction(()=>document.getElementById("notice").textContent.includes("separate monitor"));
        assert.equal(readIni(),result.replace(/^AutoPlay=1$/m,"AutoPlay=0"));
        // The stand-in records argv and exits immediately. Never run a real game.
        await page.locator("#close").click();
        await page.locator("#pick-left").click();
        await page.getByLabel("Enable this output").uncheck();
        assert(await field("outputs.forceresultlive2d").isChecked());
        await page.locator("#close").click();
        await page.locator("#pick-main").click();
        await page.locator("#desktop-rate").check();
        await field("display.refresh").selectOption("60");
        await page.locator("#close").click();
        await page.locator("#instrument").selectOption("drum");
        fs.mkdirSync(path.join(game,"prop"));
        for(const name of ["ea3-config-dm","app-config-jd","avs-config-jd"])
            fs.writeFileSync(path.join(game,"prop",name+".xml"),"");
        fs.writeFileSync(path.join(game,"launcher-test.marker"),"");
        fs.writeFileSync(path.join(dir,"gd-arena-fix.dll"),"");
        fs.copyFileSync(path.resolve(path.dirname(exe),"../tests/gd-config-editor-test.exe"),path.join(game,"spice64.exe"));
        const trace=path.join(game,"launcher-test.argv");
        await page.locator("#pick-main").click();
        await field("output.main.enabled").uncheck();
        await start.click();
        await page.locator("#display-check[open]").waitFor();
        assert.match(await page.locator("#check-details").innerText(),/Enable at least one output/);
        assert(await page.locator("#check-apply").isHidden());
        assert(await page.locator("#check-proceed").isHidden());
        assert(!fs.existsSync(trace));
        await page.locator("#check-cancel").click();
        await field("output.main.enabled").check();
        await page.getByText("Output geometry",{exact:true}).click();
        await field("output.main.width").fill("123");
        await field("output.main.height").fill("456");
        await start.click();
        await page.locator("#display-check[open]").waitFor();
        assert(!fs.existsSync(trace));
        const verified=await page.locator("#check-proceed").isHidden();
        if(verified){
            assert.match(await page.locator("#check-details").innerText(),/123×456/);
            await page.locator("#check-edit").click();
            assert.equal(await field("output.main.width").inputValue(),"123");
            await start.click();
            await page.locator("#check-apply").click();
            for(let i=0;i<60&&!fs.existsSync(trace);++i)await delay(100);
            assert.match(fs.readFileSync(trace,"utf8"),/-gdalayout\n4\n/);
            await page.waitForFunction(()=>!document.getElementById("start-game").disabled,null,{polling:100});
            assert.equal(await page.evaluate(()=>document.visibilityState),"visible","Studio stays visible after launch");
            fs.unlinkSync(trace);
            assert.equal(await field("output.main.width").inputValue(),"0");
            await page.locator("#desktop-rate").evaluate(el=>el.click());
        }else{
            await page.locator("#check-cancel").click();
            await field("output.main.width").fill("0");
            await field("output.main.height").fill("0");
        }
        await page.evaluate(()=>{
            // Simulate a high game refresh preserved from an existing INI.
            const rate=document.getElementById("display.refresh");
            rate.add(new Option("999 Hz","999"));
            rate.value="999";
            rate.dispatchEvent(new Event("change"));
            document.getElementById("close").click();
            document.getElementById("launch-options").click();
            const flags=document.getElementById("launcher.extraflags");
            flags.value='-k "extra hook.dll"';
            flags.dispatchEvent(new Event("input"));
        });
        await page.waitForFunction(()=>!document.getElementById("launch-confirm").disabled,null,{polling:100});
        await page.locator("#launch-confirm").evaluate(el=>el.click());
        await page.waitForFunction(()=>!!document.querySelector("#display-check[open]"),null,{polling:100});
        assert(!fs.existsSync(trace));
        assert(await page.locator("#check-proceed").evaluate(el=>!el.hidden));
        if(verified)assert.match(await page.locator("#check-details").textContent(),/999 Hz/);
        await page.locator("#check-proceed").evaluate(el=>el.click());
        for(let i=0;i<60&&!fs.existsSync(trace);++i)await delay(100);
        assert.match(fs.readFileSync(trace,"utf8"),/ea3-config-dm.xml\n-a\nprop\/app-config-jd.xml\n-v\nprop\/avs-config-jd.xml\n-gdalayout\n1\n-k\ngd-arena-fix.dll\n-k\nextra hook.dll\n$/);
        assert.match(readIni(),/ExtraFlags=-k "extra hook.dll"/);
        assert.match(readIni(),/Refresh=999/);
        await page.waitForFunction(()=>!document.getElementById("start-game").disabled,null,{polling:100});
        assert.equal(await page.evaluate(()=>document.visibilityState),"visible","Studio stays visible after game exit");
        await page.locator("#launch-options").click();
        await page.locator("#launch-done").click();
        assert.match(readIni(),/\[outputs\]\s+Enabled=1\s+CustomRouting=0/);
        // Verify auto-launch countdown on startup (cancel and launch now) without touching HKCU\...\Run.
        await page.locator("#pick-main").click();
        await field("display.refresh").selectOption("60");
        await page.locator("#close").click();
        assert(await page.locator("#auto-start-windows").isVisible());
        assert(await page.locator("#auto-start-windows").isEnabled());
        await field("launcher.autostartgame").check();
        await page.locator("#save").click();
        await page.waitForFunction(()=>document.getElementById("notice").textContent.startsWith("Saved."));
        assert.match(readIni(),/AutoStartGame=1/);
        fs.unlinkSync(trace);
        await page.reload();
        await page.locator("#auto-launch[open]").waitFor();
        assert.match(await page.locator("#auto-launch-message").innerText(),/DrumMania/);
        await page.locator("#auto-launch-cancel").click();
        assert(await page.locator("#auto-launch").isHidden());
        assert(!fs.existsSync(trace));
        await page.reload();
        await page.locator("#auto-launch[open]").waitFor();
        await page.locator("#auto-launch-now").click();
        for(let i=0;i<60&&!fs.existsSync(trace);++i)await delay(100);
        assert.match(fs.readFileSync(trace,"utf8"),/ea3-config-dm\.xml/);
        await page.waitForFunction(()=>!document.getElementById("start-game").disabled,null,{polling:100});
        await field("launcher.autostartgame").uncheck();
        await page.locator("#save").click();
        await page.waitForFunction(()=>document.getElementById("notice").textContent.startsWith("Saved."));
        assert.match(readIni(),/AutoStartGame=0/);
        assert(!fs.existsSync(path.join(game,"gd-arena-fix.ini")));
        passed=true;
        console.log("PASS: desktop scene, languages, settings, backup-free saves, validation and isolated game launch.");
    } finally {
        child.kill();
        if (browser) await browser.close().catch(()=>{});
        if(passed) {
            await fs.promises.rm(sandbox,{recursive:true,force:true,maxRetries:12,retryDelay:200});
        } else {
            console.log("Failed test profile and INI:",dir);
        }
    }
}
test().catch(error=>{console.error(error);process.exitCode=1;});
