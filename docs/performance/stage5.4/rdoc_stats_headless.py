import os
import sys
import traceback
import renderdoc as rd

OUT = r'C:\Users\yuminao\AppData\Local\Temp\opencode\rdoc_stats.txt'
CAP = r'D:\PRJ\NoMoreDay\docs\performance\stage5.4\nmd_stage54_frame_frame134.rdc'

lines = []
def w(s):
    lines.append(str(s))

try:
    cap = rd.OpenCaptureFile()
    status = cap.OpenFile(CAP, '', None)
    w('open_status=%s' % status)
    if status != rd.ResultCode.Succeeded:
        raise RuntimeError('OpenFile failed: %s' % status)
    res, controller = cap.OpenCapture(rd.ReplayOptions(), None)
    w('open_capture=%s' % res)
    if res != rd.ResultCode.Succeeded:
        raise RuntimeError('OpenCapture failed: %s' % res)
    api = controller.GetAPIProperties()
    w('api=%s' % (api.pipelineType,))
    actions = controller.GetRootActions()
    flat = []
    stack = [a for a in actions]
    while stack:
        a = stack.pop()
        flat.append(a)
        stack.extend(a.children or [])
    draws = [a for a in flat if a.flags & rd.ActionFlags.Drawcall]
    dispatches = [a for a in flat if a.flags & rd.ActionFlags.Dispatch]
    clears = [a for a in flat if a.flags & rd.ActionFlags.Clear]
    markers = [a for a in flat if a.flags & rd.ActionFlags.PushMarker]
    w('actions=%d draws=%d dispatches=%d clears=%d markers=%d'
      % (len(flat), len(draws), len(dispatches), len(clears), len(markers)))
    total_inst = sum(max(1, a.numInstances) for a in draws)
    w('total_instances=%d' % total_inst)
    for a in markers:
        w('marker event=%d name=%s' % (a.eventId, a.customName))
    for a in draws:
        w('draw event=%d name=%s indices=%d instances=%d' % (a.eventId, a.customName, a.numIndices, a.numInstances))
    controller.Shutdown()
except Exception:
    w('EXCEPTION')
    w(traceback.format_exc())

with open(OUT, 'w', encoding='utf-8') as f:
    f.write('\n'.join(lines))
    f.write('\n')
sys.stderr.flush()
os._exit(0)
