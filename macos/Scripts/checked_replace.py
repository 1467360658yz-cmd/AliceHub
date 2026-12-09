"""Required platform adaptations fail loudly when upstream changes."""
def replace_required(source, old, new, count=1):
    found = source.count(old)
    if found != count:
        raise ValueError(f"Adapter expected {count} matches, found {found}: {old!r}")
    return source.replace(old, new)
