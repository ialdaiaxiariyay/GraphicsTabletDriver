/* GraphicsTabletDriver - minimal i18n layer (Chinese source text -> English) */
'use strict';

(function () {
  // Keys are the Chinese source strings used in the markup and in app.js.
  const EN = {
    // ---------------------------------------------------------------- brand
    '数位板驱动 · Web 配置': 'Graphics Tablet Driver · Web Configuration',
    '数位板驱动': 'Graphics Tablet Driver',
    'Graphics Tablet Driver · Web 配置': 'Web Configuration',

    // ---------------------------------------------------------------- status
    '未连接': 'Disconnected',
    '已连接': 'Connected',
    '等待数位板…': 'Waiting for tablet…',
    '连接实时流…': 'Connecting to live stream…',
    '实时流已连接': 'Live stream connected',
    '实时流断开，正在重连': 'Live stream lost, reconnecting',

    // ---------------------------------------------------------------- tabs
    '概览': 'Overview',
    '屏幕映射': 'Screen Mapping',
    '压感': 'Pressure',
    '按键': 'Buttons',
    '滚轮': 'Wheel',
    '网页服务': 'Web Server',
    '调试': 'Debug',

    // ---------------------------------------------------------------- overview
    '设备状态': 'Device Status',
    '型号': 'Model',
    '采样率': 'Sample rate',
    '报文总数': 'Packets',
    '注入方式': 'Injection',
    '坐标范围': 'Coordinate range',
    '压感范围': 'Pressure range',
    '原始报文': 'Raw report',
    '测试画笔': 'Test pen',
    '重新连接设备': 'Reconnect device',
    '实时笔迹': 'Live stroke',
    '清空笔迹': 'Clear',
    '压力': 'Pressure',
    '坐标': 'Position',
    '合成画笔 (Windows Ink)': 'Synthetic pen (Windows Ink)',
    '鼠标事件': 'Mouse events',
    '不支持 / 未检测到': 'Not supported / not detected',
    'HID 数位板': 'HID tablet',

    // ---------------------------------------------------------------- mapping
    '把数位板的活动区域映射到指定显示器或指定矩形。拖动蓝色方框或四角可调整映射区域。':
      'Map the tablet active area to a monitor or a custom rectangle. Drag the blue box or its corners to adjust it.',
    '显示器': 'Monitor',
    '左': 'Left',
    '上': 'Top',
    '右': 'Right',
    '下': 'Bottom',
    '水平翻转': 'Flip X',
    '垂直翻转': 'Flip Y',
    '左手模式': 'Left-handed',
    '所有显示器 / 整个桌面': 'All monitors / whole desktop',
    '显示器 {0}': 'Monitor {0}',
    '显示器 {0} · {1}×{2}{3}': 'Monitor {0} · {1}×{2}{3}',
    '（主屏）': ' (primary)',
    '{0} 个显示器': '{0} monitors',

    // ---------------------------------------------------------------- pressure
    '压感曲线': 'Pressure Curve',
    '自动使用设备压感范围': 'Use the device pressure range',
    '推荐': 'recommended',
    '起始压力': 'Min pressure',
    '满压压力': 'Max pressure',
    '曲线': 'Curve',
    '平滑': 'Smoothing',
    '定位模式': 'Positioning',
    '压感注入': 'Pressure injection',
    '绝对定位 (absolute)': 'Absolute (position)',
    '相对移动 (relative)': 'Relative (movement)',
    '合成画笔 (Windows Ink，带压力)': 'Synthetic pen (Windows Ink, with pressure)',
    '鼠标事件 (兼容性最好)': 'Mouse events (best compatibility)',
    '两者同时': 'Both',
    '曲线预览': 'Curve Preview',
    '横轴为原始压力，纵轴为输出压力。曲线值 >1 更软，<1 更硬。':
      'X axis: raw pressure, Y axis: output pressure. Values above 1 are softer, below 1 harder.',
    '原始压力 →': 'Raw pressure →',
    '（设备）': ' (device)',

    // ---------------------------------------------------------------- buttons
    '快捷键 / 按键映射': 'Buttons / Key Mapping',
    '按键编号来自 HID 报文。可用动作：<code>none</code>、<code>mouse:left</code>、<code>mouse:right</code>、<code>mouse:middle</code>、<code>key:ctrl+z</code>、<code>key:f5</code>、<code>wheel:up</code>、<code>volume:up</code>。':
      'Button numbers come from the HID reports. Available actions: <code>none</code>, <code>mouse:left</code>, <code>mouse:right</code>, <code>mouse:middle</code>, <code>key:ctrl+z</code>, <code>key:f5</code>, <code>wheel:up</code>, <code>volume:up</code>.',
    '添加按键': 'Add button',
    '尚未配置按键。点击“添加按键”开始映射快捷键。':
      'No buttons configured yet. Click “Add button” to map one.',
    '按键 {0}': 'Button {0}',
    'HID 按键编号': 'HID button index',
    '删除': 'Delete',

    // ---------------------------------------------------------------- wheel
    '滚轮 / 旋钮': 'Wheel / Dial',
    '数据来源': 'Source',
    'Z 轴 (常见于滚轮)': 'Z axis (typical for a wheel)',
    '不使用': 'Not used',
    '功能': 'Function',
    '滚动': 'Scroll',
    '缩放 (Ctrl + 滚轮)': 'Zoom (Ctrl + wheel)',
    '音量': 'Volume',
    '画笔大小 ([ ])': 'Brush size ([ ])',
    '关闭': 'Off',
    '灵敏度': 'Sensitivity',
    '反向': 'Invert',

    // ---------------------------------------------------------------- web
    '网页配置服务': 'Web Configuration Server',
    '修改端口后需要重新绑定监听；保存后当前页面会自动跳转到新端口。':
      'Changing the port rebinds the listener; after saving, this page moves to the new port.',
    '监听端口': 'Port',
    '绑定地址': 'Bind address',
    '启用网页配置服务': 'Enable the web configuration server',
    '绑定 <code>0.0.0.0</code> 会允许局域网访问，请自行确认网络环境安全。':
      'Binding <code>0.0.0.0</code> exposes the server to the local network; make sure that is acceptable.',
    '在新标签页打开': 'Open in a new tab',
    '服务正在切换到端口 {0}…': 'Switching the server to port {0}…',

    // ---------------------------------------------------------------- debug
    'HID 能力': 'HID Capabilities',
    '刷新': 'Refresh',
    '注入事件（最近 64 条）': 'Injected events (last 64)',
    '左右键误触发时，看这里是否出现 <code>barrel</code>/<code>eraser</code> 标记。':
      'If clicks misbehave, check whether a <code>barrel</code>/<code>eraser</code> flag appears here.',
    '清空记录': 'Clear log',
    '系统 HID 设备': 'System HID devices',
    '暂无注入事件': 'No injected events yet',
    '未发现 HID 设备': 'No HID devices found',
    '事件': 'Event',
    '标志': 'Flags',
    '笔尖': 'Tip',
    '橡皮': 'Eraser',
    '侧键': 'Barrel',
    '是': 'yes',
    '有': 'yes',
    '无': 'no',
    '不支持': 'not supported',
    '按键数量': 'Button count',
    '使用': 'in use',
    '合集': 'Collection',
    '最小': 'Min',
    '最大': 'Max',
    '位宽': 'Bits',
    '设备': 'Device',
    '类型': 'Type',
    '画笔': 'Pen',
    '数字化仪': 'Digitizer',
    '其它': 'Other',
    '(未命名)': '(unnamed)',

    // ---------------------------------------------------------------- footer / toasts
    '配置已同步': 'Saved',
    '配置已修改，尚未保存': 'Unsaved changes',
    '恢复默认': 'Reset to defaults',
    '保存配置': 'Save',
    '读取配置失败': 'Failed to load configuration',
    '保存失败': 'Save failed',
    '配置已保存': 'Configuration saved',
    '恢复失败': 'Reset failed',
    '已恢复默认配置': 'Defaults restored',
    '确定恢复默认配置吗？当前设置会丢失。': 'Reset to defaults? Current settings will be lost.',
    '已注入一次测试笔画': 'Injected a test stroke',
    '注入失败（后端不可用）': 'Injection failed (backend unavailable)',
    '正在重新枚举设备…': 'Re-enumerating devices…',
    '操作失败': 'Operation failed',
  };

  const KEY = 'gtd.lang';
  let lang = 'zh';

  function detect() {
    const saved = localStorage.getItem(KEY);
    if (saved === 'zh' || saved === 'en') return saved;
    const nav = (navigator.language || '').toLowerCase();
    return nav.startsWith('zh') ? 'zh' : 'en';
  }

  function t(key) {
    if (lang === 'en' && Object.prototype.hasOwnProperty.call(EN, key)) return EN[key];
    return key;
  }

  function tf(key, ...args) {
    let s = t(key);
    for (let i = 0; i < args.length; i++) s = s.split('{' + i + '}').join(String(args[i]));
    return s;
  }

  function apply(root) {
    const scope = root || document;
    scope.querySelectorAll('[data-i18n]').forEach((el) => {
      el.textContent = t(el.dataset.i18n);
    });
    scope.querySelectorAll('[data-i18n-html]').forEach((el) => {
      el.innerHTML = t(el.dataset.i18nHtml);
    });
    scope.querySelectorAll('[data-i18n-title]').forEach((el) => {
      el.title = t(el.dataset.i18nTitle);
    });
    if (scope === document) {
      document.title = t('数位板驱动 · Web 配置');
      document.documentElement.lang = lang === 'zh' ? 'zh-CN' : 'en';
      document.querySelectorAll('#langSwitch button').forEach((b) => {
        b.classList.toggle('on', b.dataset.lang === lang);
      });
    }
  }

  function setLang(next) {
    lang = next === 'en' ? 'en' : 'zh';
    try { localStorage.setItem(KEY, lang); } catch (e) { /* storage disabled */ }
    apply();
    if (typeof window.onLangChange === 'function') window.onLangChange(lang);
  }

  function init() {
    lang = detect();
    document.querySelectorAll('#langSwitch button').forEach((b) => {
      b.addEventListener('click', () => setLang(b.dataset.lang));
    });
    apply();
  }

  window.t = t;
  window.tf = tf;
  window.GTD_I18N = { apply, setLang, getLang: () => lang };

  if (document.readyState === 'loading') {
    document.addEventListener('DOMContentLoaded', init);
  } else {
    init();
  }
})();
