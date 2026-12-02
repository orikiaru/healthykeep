<script>
export default {}
</script>

<style>
page { min-height: 100%; background: #eef2f1; color: #172925; font-family: "Microsoft YaHei", sans-serif; font-size: 16px; }
.client-main { max-width: 960px; margin: 24px auto; padding: 0 12px; }
.auth-panel { display: block; box-sizing: border-box; width: 100%; max-width: 560px; margin: 0 auto; padding: 30px 24px; background: white; border: 1px solid #d4dfda; }
.auth-title { display: block; margin-bottom: 22px; font-size: 27px; font-weight: 700; }
.auth-label { display: block; margin: 16px 0 6px; }
.auth-input { box-sizing: border-box; width: 100%; height: 44px; padding: 0 10px; border: 1px solid #acbcb6; border-radius: 4px; background: white; }
.auth-actions { display: flex; align-items: center; flex-wrap: wrap; gap: 10px; margin-top: 22px; }
.client-primary, .client-quiet { box-sizing: border-box; display: inline-flex; align-items: center; justify-content: center; min-height: 44px; margin: 0; padding: 0 17px; border-radius: 4px; font-size: 16px; line-height: 1.4; }
.client-primary { background: #00695b; color: white; }
.client-quiet { background: transparent; color: #14685c; }
.client-primary::after, .client-quiet::after { border: none; }
.auth-note { display: block; margin-top: 15px; color: #597168; }
.auth-error { display: block; margin-top: 15px; color: #95431b; }
</style>

<!-- #ifdef H5 -->
<style>
@media print {
  uni-page-head, .brand-header, .archive-nav, .tools-panel, .account-menu, .record-actions, .subpanel, .status, .trend-link { display: none !important; }
  body, uni-page, uni-page-wrapper, uni-page-body { background: white !important; height: auto !important; overflow: visible !important; }
  .workspace, .report-paper { margin: 0 !important; padding: 0 !important; max-width: none !important; border: 0 !important; }
  .report-section { break-inside: avoid; }
}
</style>
<!-- #endif -->
