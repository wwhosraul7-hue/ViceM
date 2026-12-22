"""Pure conversion from authenticated Win32 client crop to CG window logical-point insets.
Does not establish native window identity or authorize making it visible.
"""
import math

def content_insets(frame_width, frame_height, geometry):
    if (not isinstance(geometry,(tuple,list)) or len(geometry)!=6 or
        any(type(v) is not int or not 0<=v<=32768 for v in geometry)):
        return None
    if any(type(v) not in (int,float) or not 64<=v<=262144 or not math.isfinite(v)
           for v in (frame_width,frame_height)):
        return None
    w,h,l,t,r,b=geometry
    if w-l-r<64 or h-t-b<64:
        return None
    sx,sy=frame_width/w,frame_height/h
    if not (0.125<=sx<=8 and 0.125<=sy<=8 and abs(sx-sy)*min(w,h)<=2):
        return None
    pts=(t*sy,l*sx,b*sy,r*sx)
    if max(pts)>128 or (w-l-r)*sx<320 or (h-t-b)*sy<200:
        return None
    return pts # TOP LEFT BOTTOM RIGHT, same as native follower
