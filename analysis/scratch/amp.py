# SPDX-License-Identifier: GPL-2.0-only
# Copyright (C) 2026 csulaguy
import sys
v=[int(x) for l in sys.stdin for x in l.split() if x.lstrip('-').isdigit()]
v=v[1000:]
m=sum(v)/max(len(v),1); print('n=%d peak-to-peak %d  rms %.0f'%(len(v),max(v)-min(v),(sum((a-m)**2 for a in v)/max(len(v),1))**.5))
