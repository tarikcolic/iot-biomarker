// One small line chart per metric (small multiples, one y-axis each, never dual-axis).
// Each chart shows: the reading line, the wearer's baseline ±1σ as a gray wash,
// alert thresholds as thin dashed lines, and low-quality windows as hollow dots.
(function () {
  const css = (name) => getComputedStyle(document.documentElement).getPropertyValue(name).trim();

  function theme() {
    return {
      ink: css("--ink"), ink2: css("--ink-2"), muted: css("--muted"), grid: css("--grid"),
      axis: css("--axis"), surface: css("--surface"), series: css("--series-1"),
      band: css("--band"), critical: css("--critical"),
    };
  }

  // Vertical hairline under the hovered x position.
  const crosshair = {
    id: "crosshair",
    afterDatasetsDraw(chart) {
      const active = chart.tooltip?.getActiveElements?.() || [];
      if (!active.length) return;
      const { ctx, chartArea } = chart;
      const x = active[0].element.x;
      ctx.save();
      ctx.strokeStyle = chart.$theme.axis;
      ctx.lineWidth = 1;
      ctx.beginPath();
      ctx.moveTo(x, chartArea.top);
      ctx.lineTo(x, chartArea.bottom);
      ctx.stroke();
      ctx.restore();
    },
  };

  // Small text label at the right end of each threshold line ("40 bpm").
  const thresholdLabels = {
    id: "thresholdLabels",
    afterDatasetsDraw(chart) {
      const { ctx, chartArea, scales } = chart;
      chart.data.datasets.forEach((ds) => {
        if (ds.role !== "threshold" || !ds.data.length) return;
        const y = scales.y.getPixelForValue(ds.data[0].y);
        if (y < chartArea.top || y > chartArea.bottom) return;
        ctx.save();
        ctx.fillStyle = chart.$theme.muted;
        ctx.font = "11px system-ui, -apple-system, 'Segoe UI', sans-serif";
        ctx.textAlign = "right";
        ctx.fillText(ds.labelText, chartArea.right - 4, y - 4);
        ctx.restore();
      });
    },
  };

  // Time ticks on round local times: every 15 min (1 h window), 1 h (6 h), 3 h (24 h).
  function timeTicks(scale) {
    const span = scale.max - scale.min;
    const step = span <= 1.5 * 3600e3 ? 15 * 60e3 : span <= 7 * 3600e3 ? 3600e3 : 3 * 3600e3;
    const tz = new Date(scale.min).getTimezoneOffset() * 60e3;
    const ticks = [];
    for (let v = Math.ceil((scale.min - tz) / step) * step + tz; v <= scale.max; v += step) ticks.push({ value: v });
    scale.ticks = ticks;
  }

  class MetricChart {
    /**
     * spec: { key, field, unit, digits, baselineMetric, minStd, thresholds: [{value, label}],
     *         floor, ceil, minSpan }
     */
    constructor(canvas, spec) {
      this.canvas = canvas;
      this.spec = spec;
      this.chart = null;
    }

    destroy() {
      this.chart?.destroy();
      this.chart = null;
    }

    build() {
      this.destroy();
      const th = theme();
      const spec = this.spec;
      const fmtTime = (v) => I18N.time(new Date(v));

      this.chart = new Chart(this.canvas, {
        type: "line",
        data: { datasets: [] },
        options: {
          animation: false,
          responsive: true,
          maintainAspectRatio: false,
          normalized: true,
          interaction: { mode: "nearest", axis: "x", intersect: false },
          layout: { padding: { top: 6, right: 4 } },
          plugins: {
            legend: { display: false },
            tooltip: {
              filter: (item) => item.dataset.role === "value" || item.dataset.role === "lowq",
              backgroundColor: th.surface,
              titleColor: th.ink,
              bodyColor: th.ink2,
              borderColor: th.axis,
              borderWidth: 1,
              padding: 10,
              displayColors: false,
              callbacks: {
                title: (items) => items.length ? I18N.time(new Date(items[0].parsed.x), true) : "",
                label: (item) => {
                  const v = `${I18N.num(item.parsed.y, spec.digits)} ${spec.unit}`;
                  return item.dataset.role === "lowq" ? `${v} · ${I18N.t("class.low_quality")}` : v;
                },
              },
            },
          },
          scales: {
            x: {
              type: "linear",
              afterBuildTicks: timeTicks,
              ticks: { callback: fmtTime, color: th.muted, font: { size: 11 }, maxRotation: 0, autoSkip: true },
              grid: { color: th.grid, drawTicks: false },
              border: { color: th.axis },
            },
            y: {
              ticks: {
                color: th.muted, font: { size: 11 }, maxTicksLimit: 5,
                callback: (v) => I18N.num(v, spec.tickDigits ?? 0),
              },
              grid: { color: th.grid, drawTicks: false },
              border: { display: false },
            },
          },
        },
        plugins: [crosshair, thresholdLabels],
      });
      this.chart.$theme = th;
    }

    update({ readings, baseline, from, to, intervalS, minQuality }) {
      if (!this.chart) this.build();
      const th = this.chart.$theme;
      const spec = this.spec;
      const gapMs = intervalS * 2500;

      const good = [];
      const low = [];
      let prev = null;
      for (const r of readings) {
        const y = r[spec.field];
        if (y === null || y === undefined) continue;
        const x = Date.parse(r.timestamp);
        if (r.quality < minQuality) { low.push({ x, y }); continue; }
        if (prev !== null && x - prev > gapMs) good.push({ x: prev + 1, y: null }); // break the line over gaps
        good.push({ x, y });
        prev = x;
      }

      // y-range from the data and baseline band, so a quiet signal is not flattened.
      const values = good.concat(low).map((p) => p.y).filter((v) => v !== null);
      const b = baseline?.ready ? baseline.metrics.find((m) => m.metric === spec.baselineMetric) : null;
      const sd = b ? Math.max(b.stdDev, spec.minStd ?? 0) : 0;
      if (b) values.push(b.mean - sd, b.mean + sd);
      let lo = values.length ? Math.min(...values) : spec.floor;
      let hi = values.length ? Math.max(...values) : spec.floor + spec.minSpan;
      if (hi - lo < spec.minSpan) { const mid = (hi + lo) / 2; lo = mid - spec.minSpan / 2; hi = mid + spec.minSpan / 2; }
      const pad = (hi - lo) * 0.12;
      lo -= pad; hi += pad;

      // Show a threshold only when the data comes near it.
      const span = hi - lo;
      const thresholds = (spec.thresholds || []).filter((t) => t.value >= lo - span * 0.35 && t.value <= hi + span * 0.35);
      for (const t of thresholds) { lo = Math.min(lo, t.value - pad); hi = Math.max(hi, t.value + pad); }
      if (spec.floor !== undefined) lo = Math.max(lo, spec.floor);
      if (spec.ceil !== undefined) hi = Math.min(hi, spec.ceil);

      const datasets = [];
      if (b) {
        datasets.push(
          { role: "band", data: [{ x: from, y: b.mean + sd }, { x: to, y: b.mean + sd }], borderWidth: 0, pointRadius: 0, fill: false },
          { role: "band", data: [{ x: from, y: b.mean - sd }, { x: to, y: b.mean - sd }], borderWidth: 0, pointRadius: 0, fill: "-1", backgroundColor: th.band },
        );
      }
      for (const t of thresholds) {
        datasets.push({
          role: "threshold", labelText: t.label, data: [{ x: from, y: t.value }, { x: to, y: t.value }],
          borderColor: th.critical, borderWidth: 1, borderDash: [4, 4], pointRadius: 0, fill: false,
        });
      }
      datasets.push({
        role: "value", data: good, borderColor: th.series, backgroundColor: th.series, borderWidth: 2,
        borderJoinStyle: "round", borderCapStyle: "round", tension: 0, spanGaps: false,
        pointRadius: (ctx) => (ctx.dataIndex === good.length - 1 ? 4 : 0), // end-dot on the latest value
        pointBorderColor: th.surface, pointBorderWidth: 2,
        pointHoverRadius: 5, pointHoverBorderWidth: 2, pointHoverBorderColor: th.surface,
      });
      datasets.push({
        role: "lowq", data: low, showLine: false, pointRadius: 4, pointHoverRadius: 5,
        pointBackgroundColor: th.surface, pointBorderColor: th.muted, pointBorderWidth: 1.5,
      });

      const c = this.chart;
      c.data.datasets = datasets;
      c.options.scales.x.min = from;
      c.options.scales.x.max = to;
      // Suggested bounds let Chart.js round the axis to clean tick values.
      c.options.scales.y.suggestedMin = lo;
      c.options.scales.y.suggestedMax = hi;
      c.options.scales.y.min = spec.floor !== undefined && lo <= spec.floor ? spec.floor : undefined;
      c.options.scales.y.max = spec.ceil;
      c.update("none");
    }
  }

  window.Charts = { MetricChart };
})();
