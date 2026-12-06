// Exercise the released executable against a disposable profile and INI.
const assert = require("node:assert/strict");
const fs = require("node:fs");
const os = require("node:os");
const path = require("node:path");
const {spawn} = require("node:child_process");
const {setTimeout: delay} = require("node:timers/promises");
const {chromium} = require("playwright-core");

async function test() {
    const root = path.resolve(__dirname, "..");
    const exe = path.resolve(process.argv[2] || path.join(root, "build/release/dist/gd-arena-config.exe"));
    const dir = fs.mkdtempSync(path.join(os.tmpdir(), "gd-studio-ui-"));
    const ini = path.join(dir, "配置.ini");
    const template = fs.readFileSync(path.join(root, "gd-arena-fix.ini"),"utf8");
    fs.writeFileSync(ini,template.replace(/^(\[outputs\]\r?\n)Enabled=1/m,"$1Enabled=0")
        .replace(/^Refresh=120$/m,"Refresh=60").replace(/^AnimationTiming=2$/m,"AnimationTiming=0")
        .replace(/^NoteSmoothing=1$/m,"NoteSmoothing=0"));
    fs.appendFileSync(ini, "\n[extra]\nuntouched=42\n");
    const profile = path.join(dir, "profile");
    const child = spawn(exe, ["--config", ini], {env:{...process.env,
        WEBVIEW2_USER_DATA_FOLDER:profile, WEBVIEW2_ADDITIONAL_BROWSER_ARGUMENTS:"--remote-debugging-port=0"}});
    let browser, passed=false;
    try {
        const endpoint = path.join(profile, "EBWebView", "DevToolsActivePort");
        for (let i=0; i<160 && !fs.existsSync(endpoint); ++i) await delay(250);
        const port = fs.readFileSync(endpoint,"utf8").split(/\r?\n/)[0];
        browser = await chromium.connectOverCDP("http://127.0.0.1:" + port);
        const context = browser.contexts()[0];
        const page = context.pages()[0] || await context.waitForEvent("page");
        await page.waitForURL("https://studio.invalid/index.html");
        await page.emulateMedia({reducedMotion:"reduce"});
        await page.waitForFunction(() => document.getElementById("file")?.textContent.includes(".ini"));
        assert.equal(await page.locator("#scene canvas").count(),1);
        await page.locator("#language").selectOption("en");
        assert.equal(await page.locator("#pick-main small").textContent(),"Disabled");
        await page.getByLabel("Enable plugin",{exact:true}).check();
        assert.equal(await page.locator("#pick-main small").textContent(),"Enabled");
        assert.equal(await page.locator("#leaders polyline[points]").count(),4);
        await page.locator("#pick-touch").click();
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
                await page.locator("#panel-title").focus();
                await page.mouse.move(0,0);
                await page.waitForFunction(()=>performance.getEntriesByType("resource").filter(r=>r.name.endsWith(".webp")).length>=5);
                await page.waitForTimeout(800);
                await page.locator("main").screenshot({scale:"css",path:path.join(output,model==="drum"?"drummania.png":"guitarfreaks.png")});
            }
            await capture.send("Emulation.clearDeviceMetricsOverride");
            await capture.detach();
        }
        await page.reload();
        await page.waitForFunction(()=>document.getElementById("file").textContent.includes(".ini"));
        const metrics = await context.newCDPSession(page);
        for (const [width,height] of [[1280,620],[1024,560]]) {
            await metrics.send("Emulation.setDeviceMetricsOverride",{width,height,deviceScaleFactor:1,mobile:false});
            const overflow = await page.evaluate(() => {
                const sheet = document.getElementById("sheet");
                const language = document.getElementById("language");
                const issues = [];
                for (const locale of ["en","zh-CN","zh-TW"]) {
                    language.value = locale;
                    language.dispatchEvent(new Event("change"));
                    for (const role of ["general","main","left","right","touch"]) {
                        if (role !== "general") document.getElementById("pick-"+role).click();
                        sheet.querySelectorAll("details").forEach(section => section.open = true);
                        if (sheet.scrollHeight > sheet.clientHeight + 1 || sheet.scrollWidth > sheet.clientWidth + 1)
                            issues.push({locale,role,needed:sheet.scrollHeight,available:sheet.clientHeight});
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
        const field = id => page.locator('[id="' + id + '"]');
        assert(!await field("outputs.enabled").isChecked());
        await field("outputs.enabled").check();
        await page.locator("#pick-main").focus();
        await page.keyboard.press("Enter");
        await page.locator("details[data-group=rendering] summary").click();
        assert.equal(await field("display.refresh").inputValue(),"120");
        assert.equal(await field("display.animationtiming").inputValue(),"2");
        assert(await field("display.notesmoothing").isChecked());
        const rates = ["60","90","120","144","160","240","360"];
        for(const [id,rate] of [["display.refresh","160"],["output.main.refresh","240"]]) {
            if(id.startsWith("output.")) await page.getByLabel("使用桌面刷新率").uncheck();
            assert.deepEqual(await field(id).locator("option").evaluateAll(opts=>opts.map(o=>o.value)),rates);
            await field(id).selectOption(rate);
        }
        await page.locator("#language").selectOption("zh-TW");
        assert(!await page.locator("#save").isVisible());
        await page.locator("#close").click();
        assert.equal(await page.locator("#panel-title").textContent(),"設定");
        await page.locator("#save").click();
        await page.waitForFunction(()=>document.getElementById("notice").textContent.includes("已儲存"));
        const result = fs.readFileSync(ini,"utf8");
        assert.match(result,/Refresh=160/);
        assert.match(result,/AnimationTiming=2/);
        assert.match(result,/NoteSmoothing=1/);
        assert.match(result,/Refresh=240/);
        assert.match(result,/untouched=42/);
        assert(fs.readdirSync(dir).some(name=>name.includes(".bak-")));
        await page.getByText("重新載入檔案",{exact:true}).click();
        await page.locator("#language").selectOption("en");
        await field("outputs.enabled").uncheck();
        await page.locator("#save").click();
        await page.waitForFunction(()=>document.getElementById("notice").textContent.startsWith("Saved."));
        assert.match(fs.readFileSync(ini,"utf8"),/\[outputs\]\s+Enabled=0/);
        await field("outputs.enabled").check();
        await page.locator("#save").click();
        await page.waitForFunction(()=>document.getElementById("notice").textContent.startsWith("Saved."));
        await page.locator("#pick-left").focus();
        await page.keyboard.press("Enter");
        await page.getByLabel("Enable this output").check();
        await page.keyboard.press("Escape");
        await page.locator("#save").click();
        await page.waitForFunction(()=>document.getElementById("notice").textContent.includes("separate monitor"));
        assert.equal(fs.readFileSync(ini,"utf8"),result);
        passed=true;
        console.log("PASS: desktop scene, languages, refresh selection, save, reload, backup and validation.");
    } finally {
        child.kill();
        if (browser) await browser.close().catch(()=>{});
        if(passed) {
            await fs.promises.rm(dir,{recursive:true,force:true,maxRetries:12,retryDelay:200});
        } else {
            console.log("Failed test profile and INI:",dir);
        }
    }
}
test().catch(error=>{console.error(error);process.exitCode=1;});
