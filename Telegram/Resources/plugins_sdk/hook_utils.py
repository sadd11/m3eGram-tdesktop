# m3eGram plugin SDK - hook helpers.
#
# Reflection-style helpers are not applicable on desktop; this module keeps
# the import surface exteraGram plugins expect and provides small utilities.


def safe_call(fn, *args, **kwargs):
    try:
        return fn(*args, **kwargs)
    except Exception:
        return None
