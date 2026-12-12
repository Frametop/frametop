"""framenpu's completion checks as ft-npud wants them (install_checks, once framenpu is importable): a request
whose job completed and was acknowledged but whose metadata check fails (a refused descriptor, or the job over its
20 ms budget on a hot DSP) is Refused, answered BAD, since the session is sound; framenpu would call that
RecoveryRequired. A failed completion check logs the kernel workers' rows first."""
import struct


class Refused(ValueError):
    """a request whose job completed and was acknowledged, but whose outputs can't be used: answered BAD"""


def install_checks(log):
    import framenpu.mercury_runtime as R
    import hardware_teacher_link as HL
    metadata, complete = R._segment_metadata, HL.linked_completion

    def checked(output, *rest, **kw):
        try:
            return metadata(output, *rest, **kw)
        except R.RecoveryRequired as e:
            words = struct.unpack('<256I', output[:1024].ljust(1024, b'\0'))
            raise Refused('%s: refused descriptor %d, worker failure %d, words %s' % (
                e, words[3] - 1, words[4], [(i, w) for i, w in enumerate(words) if w])) from None

    def completion(result, *rest, **kw):
        try:
            return complete(result, *rest, **kw)
        except Exception:
            for row in result.workers:     # 2 status (2: a fault), 3 its SSR (cause in the low byte), 4 pc, 5 address
                log('worker ' + ' '.join('%x' % w for w in row))
            log('output ' + ' '.join('%x' % w for w in struct.unpack('<16I', bytes(result.output[:64]).ljust(64, b'\0'))))
            raise
    R._segment_metadata, HL.linked_completion = checked, completion
