// Fenestra 技术方案 · 图表
(function () {
  var style = getComputedStyle(document.documentElement);
  var accent = style.getPropertyValue('--accent').trim();
  var accent2 = style.getPropertyValue('--accent2').trim();
  var ink = style.getPropertyValue('--ink').trim();
  var muted = style.getPropertyValue('--muted').trim();
  var rule = style.getPropertyValue('--rule').trim();

  var el = document.getElementById('chart-perf');
  if (!el) return;

  var chart = echarts.init(el, null, { renderer: 'svg' });

  chart.setOption({
    animation: false,
    textStyle: { fontFamily: "'Instrument Sans','Microsoft YaHei','PingFang SC',sans-serif" },
    color: [muted, accent2, accent],
    tooltip: {
      trigger: 'axis',
      appendToBody: true,
      axisPointer: { type: 'shadow' }
    },
    legend: {
      data: ['Electron', 'Tauri', 'Fenestra 目标'],
      top: 0,
      textStyle: { color: ink, fontSize: 12 }
    },
    grid: { left: 54, right: 24, top: 56, bottom: 42 },
    xAxis: {
      type: 'category',
      data: ['二进制体积', '冷启动耗时', '常驻内存'],
      axisLine: { lineStyle: { color: rule } },
      axisTick: { show: false },
      axisLabel: { color: ink, fontSize: 13 }
    },
    yAxis: {
      type: 'log',
      min: 1,
      max: 150,
      name: '相对指数',
      nameTextStyle: { color: muted },
      axisLabel: { color: muted },
      axisLine: { show: false },
      axisTick: { show: false },
      splitLine: { lineStyle: { color: rule } }
    },
    series: [
      {
        name: 'Electron',
        type: 'bar',
        data: [100, 100, 100],
        barGap: '12%',
        itemStyle: { color: muted, opacity: 0.55 },
        label: { show: true, position: 'top', color: muted, fontSize: 11 }
      },
      {
        name: 'Tauri',
        type: 'bar',
        data: [5, 40, 55],
        itemStyle: { color: accent2 },
        label: { show: true, position: 'top', color: accent2, fontSize: 11 }
      },
      {
        name: 'Fenestra 目标',
        type: 'bar',
        data: [1.8, 28, 38],
        itemStyle: { color: accent },
        label: { show: true, position: 'top', color: accent, fontSize: 11 }
      }
    ]
  });

  window.addEventListener('resize', function () { chart.resize(); });
})();
