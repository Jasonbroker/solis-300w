"""Run normal, lost-write, NACK and DMA cases against the linked ARM code."""
from test_channel_limits import check

if __name__=='__main__':
    for slot in (1,0):
        for case in ('cold','delayed','retained','timeout','partial','nack','ignored'):
            check(slot,case)
