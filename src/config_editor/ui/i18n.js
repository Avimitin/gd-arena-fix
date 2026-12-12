const entries = {
  keyboard:["Key bindings","按键绑定","按鍵綁定"],
  enablePlugin:["Enable the plugin in Settings to use these keys.","请在设置中启用插件以使用这些按键。","請在設定中啟用外掛以使用這些按鍵。"],
  navigation:["Enable keyboard navigation","启用键盘导航","啟用鍵盤導覽"],
  captureHelp:["Choose an action and press one or two keys together. Esc cancels. Save and restart the game to apply.","点击按键后按下一个键或同时按两个键。Esc 取消。保存并重启游戏后生效。","點選按鍵後按下一個鍵或同時按兩個鍵。Esc 取消。儲存並重新啟動遊戲後生效。"],
  captureNow:["Press keys…","请按键…","請按鍵…"],
  badKey:["Use letters, digits, arrows, F1–F12 or a navigation key.","请使用字母、数字、方向键、F1–F12 或导航键。","請使用字母、數字、方向鍵、F1–F12 或導覽鍵。"],
  keyConflict:["Binding overlaps with ","按键冲突 • ","按鍵衝突 • "],
  clearKey:["Clear","清除","清除"],
  restoreKeys:["Restore default keys","恢复默认按键","還原預設按鍵"],
  keyleft:["Left","左","左"], keyright:["Right","右","右"],keyup:["Up","上","上"],keydown:["Down","下","下"],
  fastLogin:["Fast login","快速登录","快速登入"],
  fastLoginHelp:["Shorten the caution after entry.","缩短登录后的注意事项动画。","縮短登入後的注意事項動畫。"],
  fastStartup:["Fast startup","快速启动","快速啟動"],
  fastStartupHelp:["Batch textures, cache font glyphs and overlap startup tasks during solo play.","批量加载纹理、缓存字形，单机启动时同步处理多项任务。","批次載入材質、快取字形，單機啟動時同步處理多項工作。"],
  keyaccept:["Confirm","确认","確認"], keyback:["Back / Apply","返回 / 应用","返回 / 套用"], keyvolume:["Volume","音量","音量"],
  premiumexit:["End Premium Free","结束 Premium Free","結束 Premium Free"], keyrestart:["Restart song","重新演奏","重新演奏"], keyendsong:["End song","中途结束","中途結束"],
  holdKeys:["Hold shortcuts","长按操作","長按操作"],
  spiceNote:["Keep these keys separate from Spice bindings. Test and Service stay in Spice.","请避开 Spice 的按键。测试和服务键仍在 Spice 中设置。","請避開 Spice 的按鍵。測試和服務鍵仍在 Spice 中設定。"],
  customRouting:["Custom output routing","自定义输出路由","自訂輸出路由"],
  ownerPlugin:["GD Arena Fix manages outputs and accepts game touch input only on the routed Touch panel.","GD Arena Fix 管理画面输出，仅通过已路由的触摸屏接收游戏触摸输入。","GD Arena Fix 管理畫面輸出，僅透過已路由的觸控螢幕接收遊戲觸控輸入。"],
  ownerSpice:["Spice2x manages outputs and handles touch input on its subscreen overlay.","Spice2x 管理画面输出，并处理副屏叠加窗口的触摸输入。","Spice2x 管理畫面輸出，並處理副螢幕浮動視窗的觸控輸入。"],
  leftCharacterNote:["Turning off Live2D here or disabling the left output also hides the character on the center monitor’s results screen.","关闭此处的 Live2D 或禁用左侧输出，也会隐藏中央显示器结算画面中的角色。","關閉此處的 Live2D 或停用左側輸出，也會隱藏中央螢幕結算畫面中的角色。"],
  diagnose:["Display diagnostics","显示诊断","顯示診斷"],
  outputOn:["Enabled","已启用","已啟用"], outputOff:["Disabled","已停用","已停用"],
  plugin:["Enable plugin","启用插件","啟用外掛程式"], path:["Configuration file","配置文件路径","設定檔路徑"],
  pluginOff:["Plugin is off. Your output assignments are retained.","插件已关闭，输出配置将保留。","外掛程式已停用，輸出配置將保留。"],
  general:["Settings","设置","設定"], cabinet:["Cabinet model","机台型号","機台型號"], language:["Language","语言","語言"],
  main:["Center monitor","中央显示器","中央螢幕"], left:["Left monitor","左侧显示器","左側螢幕"], right:["Right monitor","右侧显示器","右側螢幕"], touch:["Touch panel","触摸屏","觸控螢幕"],
  hint:["Select a screen or its label to configure it · Drag to rotate","点击屏幕或标签以配置输出 · 拖动可旋转机台","點選螢幕或標籤以設定輸出 · 拖曳可旋轉機台"], reset:["Reset view","重置视角","重設視角"], close:["Close settings","关闭设置","關閉設定"],
  save:["Save","保存","儲存"], saveAs:["Save as…","另存为…","另存新檔…"], reload:["Reload file","重新加载文件","重新載入檔案"], open:["Open INI in Notepad","用记事本打开 INI","以記事本開啟 INI"],
  pending:["Unsaved changes","有未保存的更改","有未儲存的變更"], saved:["Saved. Restart the game to apply.","已保存。重启游戏后生效。","已儲存。重新啟動遊戲後生效。"], discard:["Discard unsaved changes and reload?","放弃未保存的更改并重新加载？","捨棄未儲存的變更並重新載入？"],
  enabled:["Enable this output","启用此输出","啟用此輸出"], monitor:["Destination monitor","目标显示器","目標螢幕"], primary:["Primary display","主显示器","主螢幕"], mode:["Presentation","显示模式","顯示模式"], exclusive:["Exclusive fullscreen","独占全屏","獨佔全螢幕"], borderless:["Borderless window","无边框窗口","無邊框視窗"],
  fit:["Image fit","画面缩放","畫面縮放"], contain:["Keep aspect ratio","保持宽高比","保持長寬比"], stretch:["Stretch to fill","拉伸填满","延展填滿"], desktop:["Use desktop refresh rate","使用桌面刷新率","使用桌面更新率"], refresh:["Output refresh rate","输出刷新率","輸出更新率"], timing:["Game refresh rate","游戏刷新率","遊戲更新率"],
  size:["Game render size","游戏渲染分辨率","遊戲算繪解析度"], animation:["Animation timing","动画时序","動畫時序"], original:["Original","原始","原始"], speed:["Correct speed","校正速度","校正速度"], smooth:["Interpolate movement","运动插值","動作插值"], smoothing:["Smooth note movement","平滑音符移动","平滑音符移動"],
  characters:["Render Live2D characters","显示 Live2D 角色","顯示 Live2D 角色"], geometry:["Output geometry","输出区域","輸出區域"], width:["Width (0 = auto)","宽度（0 为自动）","寬度（0 為自動）"], height:["Height (0 = auto)","高度（0 为自动）","高度（0 為自動）"], x:["Horizontal offset (px)","水平偏移（像素）","水平位移（像素）"], y:["Vertical offset (px)","垂直偏移（像素）","垂直位移（像素）"],
  rendering:["Game rendering","游戏渲染","遊戲算繪"], routing:["Output routing","输出路由","輸出路由"], custom:["Custom layout","自定义布局","自訂配置"], game:["Game controlled","由游戏控制","由遊戲控制"], missing:["When a monitor is missing","显示器断开时","螢幕中斷連線時"], off:["Disable output","关闭输出","停用輸出"], diagnostics:["Diagnostic logging","诊断日志","診斷記錄"], disable2d:["Disable side characters","关闭侧屏角色","停用側螢幕角色"], disableCopies:["Disable side compositing","关闭侧屏合成","停用側螢幕合成"],
  restore:["Restore game rendering defaults","恢复游戏渲染默认值","還原遊戲算繪預設值"], inventory:["Refresh displays","刷新显示器列表","重新偵測螢幕"], identify:["Identify displays","识别显示器","識別螢幕"], previous:["Current file value","文件中的当前值","檔案中的目前值"], choose:["Choose a monitor","选择显示器","選取螢幕"],
  inactive:["Game controls output placement. Choose Custom layout in Settings to edit routing.","输出位置由游戏控制。在设置中选择「自定义布局」可编辑输出。","輸出位置由遊戲控制。在設定中選取「自訂配置」即可編輯輸出。"],
  conflict:["The file changed on disk. Reload or use Save as.","文件已被其他程序更改。请重新加载或另存为。","檔案已被其他程式變更。請重新載入或另存新檔。"],
  invalid:["Check the value for this setting.","请检查此项设置。","請檢查此項設定。"], exclusiveError:["Exclusive outputs need separate monitors.","独占全屏输出必须使用不同的显示器。","獨佔全螢幕輸出必須使用不同的螢幕。"], pairError:["Enter two positive dimensions or set both to zero.","请填写两个正数，或将宽高都设为零。","請填寫兩個正數，或將寬高都設為零。"],
  fileError:["File operation failed","文件操作失败","檔案操作失敗"], conversion:["Saving converts this file to UTF-16 LE.","保存时将文件转换为 UTF-16 LE。","儲存時會將檔案轉換為 UTF-16 LE。"], env:["Active environment overrides","生效的环境变量","生效的環境變數"], flat:["Select a screen","选择屏幕","選取螢幕"]
};
export const languages = ["en","zh-CN","zh-TW"];
export function initialLanguage() {
  const saved = localStorage.getItem("studio.locale");
  if(languages.includes(saved)) return saved;
  const system = navigator.language.toLowerCase();
  if(!system.startsWith("zh")) return "en";
  return /hant|tw|hk|mo/.test(system) ? "zh-TW" : "zh-CN";
}
export function translate(locale,key) { return entries[key][languages.indexOf(locale)]; }
