// UI-31 atlas sources. Dynamic text and timing windows belong to gameplay.
const fs=require('node:fs');
const path=require('node:path');
const assert=require('node:assert/strict');
const bundle=process.env.UI_NODE_MODULES||path.resolve(path.dirname(process.execPath),'..','node_modules');
const sharp=require(require.resolve('sharp',{paths:[bundle]}));
const root=path.resolve(__dirname,'..');
const mint='#8fe8dd', gold='#f2bb69', orange='#f5986a', smoke='#1c3442';
const rect=(x,y,w,h,color)=>`<rect x="${x}" y="${y}" width="${w}" height="${h}" fill="${color}"/>`;
const stroke=(d,c,w=1.6)=>`<path d="${d}" fill="none" stroke="${c}" stroke-width="${w}" stroke-linecap="round" stroke-linejoin="round"/>`;
const panel=(w,h)=>`<rect x="1.5" y="1.5" width="${w-3}" height="${h-3}" rx="5" fill="#0b1820" fill-opacity=".90" stroke="#607985"/>`;
const track=(w,h,c)=>`<rect x=".5" y=".5" width="${w-1}" height="${h-1}" rx="3" fill="${c}" stroke="#566c78"/>`;
const notch=Array.from({length:15},(_,i)=>stroke(`M${16+16*i} 24v4`,'#496672',.9)).join('');
const art={
  mine_boss_frame:[192,64,panel(192,64),12],
  mine_boss_health_track:[256,16,track(256,16,'#182832')],
  mine_boss_absorb_track:[256,10,track(256,10,'#162936')],
  mine_timing_empty_track:[256,32,track(256,32,'#122833')+notch],
  mine_strike_empty:[24,24,stroke('M5 12 12 5l7 7-7 7z','#77949f')],
  mine_strike_failed:[24,24,stroke('M5 12 12 5l7 7-7 7z',orange)+stroke('m9 9 6 6m0-6-6 6',orange)],
  mine_phase_absorb:[32,32,stroke('M16 3 5 8v8c0 6 7 11 11 13 4-2 11-7 11-13V8z',mint)+stroke('M16 9v12m-4-4 4 4 4-4',mint)],
  mine_phase_burst:[32,32,`<circle cx="16" cy="16" r="9" fill="none" stroke="${mint}" stroke-width="2"/>`+stroke('M16 2v5m0 18v5M2 16h5m18 0h5m-13-5-5 5 5 3',mint)],
  mine_phase_volley:[32,32,stroke('M5 7l8 9-8 9m7-18 8 9-8 9m7-18 8 9-8 9',orange,2.2)],
  mine_phase_enraged:[32,32,stroke('M16 3 29 24H3z M16 10v8m0 3h.1',gold,2.2)],
  mine_phase_charge:[32,32,stroke('M5 10h13m-13 12h13m-5-16 12 10-12 10',orange,2)],
};
async function main(){
 const assets={};
 const filename=path.join(root,'ui_manifest.json');
 const manifest=JSON.parse(fs.readFileSync(filename,'utf8'));
 for(const [name,[w,h,body,inset]] of Object.entries(art)){
    const svg=`Source/Components/${name}.svg`, png=`Export/Components/${name}.png`;
    const data=`<svg xmlns="http://www.w3.org/2000/svg" width="${w}" height="${h}" viewBox="0 0 ${w} ${h}">${body}</svg>\n`;
    fs.writeFileSync(path.join(root,svg),data);
    const info=await sharp(Buffer.from(data)).png().toFile(path.join(root,png));
    assert.equal(info.width,w);assert.equal(info.height,h);
    assets[name]={svg,png,width:w,height:h,role:'UI-31',...(inset?{nine_slice_inset:[inset,inset,inset,inset]}:{})};
 }
 Object.assign(manifest.components,assets);
 manifest.mine_combat_ui={contract:'Source/mine_combat_ui.json',runtime_validation:'art delivery only'};
 fs.writeFileSync(filename,JSON.stringify(manifest,null,2)+'\n');
 const out={request:'UI-31',assets,
    boss:{anchor:'top safe centre below mission line',reference_box_1280x800:[411,68,458,122],
        health:'live HP / max HP', absorb:'live intake / threshold', rage:'separate symbol and text',
        prompts:{ChargeWindup:'돌진 경로에서 벗어나세요',Absorb:'사격 중지',EnergyWindup:'푸른 원으로 대피',Volley:'계속 이동'}},
    extraction:{reference_box_1280x800:[320,512,640,216],valid_and_precision:'project actual runtime bounds into the empty track',
        stages:[2,3],retry_marks:[0,1,2,3],failure_cues:['체력 피해','경보','3회 실패 시 자원 소실'],
        input_action:'timing press',alternate_skip:false},
    ground_telegraph:'Resource/Documentation/encounter_vfx_v4.json'};
 fs.writeFileSync(path.join(root,'Source/mine_combat_ui.json'),JSON.stringify(out,null,2)+'\n');
 console.log('UI-31',Object.keys(assets).length);
}
main().catch(error=>{console.error(error);process.exitCode=1;});
