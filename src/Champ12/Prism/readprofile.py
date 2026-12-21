from pathlib import Path
import numpy as np,sys
def summarize(file):
 a=np.loadtxt(file,delimiter=',',dtype=np.int64,skiprows=1)
 ix=[0,1,5,6,7,8,9,10,11,12,13,14,2,3,4]
 d=np.diff(a[:,np.add(ix,2)],axis=1)*1e3/a[:,1:2]
 print(file,"(median)",np.median(d.sum(axis=1)))
 for label,x in zip('field floor walls h1 l1 h2 l2 b1 c1 b2 c2 end models film'.split(),d.T):print(label,'%.4f   %.4f   %.4f'%(*np.quantile(x,[.1,.5,.9]),))
for f in sys.argv[1:]:summarize(f)
