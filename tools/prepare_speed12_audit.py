#!/usr/bin/env python3
"""Local XRoar SAM-rate audit; source restored, no ROMs distributed. GPL-2.0-or-later."""
from pathlib import Path
import sys,subprocess,shutil,ast
root=Path(sys.argv[1]);out=Path(sys.argv[2]);p=root/'src/mc6883.c';original=p.read_text()
assert 'avb_speed_report' not in original
stats='''
static unsigned long avb_speed_io, avb_speed_bad, avb_speed_rom, avb_speed_changes;
static unsigned avb_speed_last;
static int avb_speed_enabled=-1;
static void avb_speed_report(void) {
 fprintf(stderr,"AVB_SPEED_AUDIT io=%lu bad=%lu fast=%lu changes=%lu final=%u\\n",avb_speed_io,avb_speed_bad,avb_speed_rom,avb_speed_changes,avb_speed_last);
}
'''
probe='''
 if(avb_speed_enabled<0) {
  avb_speed_enabled=getenv("AVB_SPEED_AUDIT")!=NULL;
  if(avb_speed_enabled)atexit(avb_speed_report);
 }
 if(avb_speed_enabled) {
  if(sam->R!=avb_speed_last)avb_speed_changes++;
  avb_speed_last=sam->R;
  if(A==0xff20 || A==0xff22) {
   avb_speed_io++;
   struct MC6809 *cpu=xroar.machine ? (struct MC6809 *)part_component_by_id(&xroar.machine->part,"CPU") : NULL;
   if(sam->R && cpu && cpu->reg_pc<0x8000) {
    avb_speed_bad++;
    if(avb_speed_bad<12)fprintf(stderr,"AVB_SPEED_BAD addr=%04x read=%d rate=%u pc=%04x\\n",A,RnW,sam->R,cpu->reg_pc);
   }
  }
 }
'''
s=original.replace('#include <stdint.h>','#include <stdint.h>\n#include <stdio.h>\n#include "xroar.h"\n#include "machine.h"\n#include "mc6809/mc6809.h"')
s=s.replace('static int mc6883_mem_cycle(void *sptr, bool RnW, uint16_t A) {',stats+'\nstatic int mc6883_mem_cycle(void *sptr, bool RnW, uint16_t A) {')
s=s.replace('\tint ncycles;\n\tbool fast_cycle;',probe+'\n\tint ncycles;\n\tbool fast_cycle;',1)
s=s.replace('fast_cycle = (sam->R & 0x2) || (sam->R == 0x1 && !(is_RAM || is_IO0));','fast_cycle = (sam->R & 0x2) || (sam->R == 0x1 && !(is_RAM || is_IO0));\n if(avb_speed_enabled && fast_cycle && A>=0x8000 && A<0xff00)avb_speed_rom++;')
kp=root/'src/xroar.c';ko=kp.read_text()
fixture=Path(__file__).resolve().parents[1]/'games/meteor/prepare_key_test.py'
node=next(n for n in ast.parse(fixture.read_text()).body if isinstance(n,ast.Assign) and any(isinstance(t,ast.Name) and t.id=='inject' for t in n.targets))
ki=ast.literal_eval(node.value)
assert 'AVB_KEYTEST' not in ko
try:
 kp.write_text(ko.replace('void xroar_run(int ncycles) {',ki))
 p.write_text(s);subprocess.run(['make','-C',str(root/'src'),'-j4'],check=True);shutil.copy2(root/'src/xroar',out)
finally:
 p.write_text(original);kp.write_text(ko)
print('SAM-audit binary',out,'; source restored')
