# WafGram plugin SDK - settings row helpers.
#
# create_settings() may return these objects or plain dicts; each object
# serializes to the row format the settings UI understands.


class _Row:
    _type = "text"

    def __init__(self, **kwargs):
        self._data = dict(kwargs)
        self._data.setdefault("type", self._type)

    def to_dict(self):
        return dict(self._data)


class Header(_Row):
    _type = "header"

    def __init__(self, text="", **kwargs):
        super().__init__(text=text, **kwargs)


class Divider(_Row):
    _type = "divider"


class Text(_Row):
    _type = "text"

    def __init__(self, text="", subtext="", **kwargs):
        super().__init__(text=text, subtext=subtext, **kwargs)


class Input(_Row):
    _type = "input"

    def __init__(self, key, text="", default=None, subtext="", **kwargs):
        super().__init__(
            key=key, text=text, default=default, subtext=subtext, **kwargs
        )


class EditText(Input):
    _type = "edittext"


class Switch(_Row):
    _type = "switch"

    def __init__(self, key, text="", default=False, subtext="", **kwargs):
        super().__init__(
            key=key, text=text, default=default, subtext=subtext, **kwargs
        )


class Selector(_Row):
    _type = "selector"

    def __init__(self, key, text="", options=None, default=None,
                 subtext="", *, items=None, **kwargs):
        super().__init__(
            key=key,
            text=text,
            items=items if items is not None else (options or []),
            default=default,
            subtext=subtext,
            **kwargs,
        )


# exteraGram-compatible aliases.
TextRow = Text
InputRow = Input
SwitchRow = Switch
SelectorRow = Selector
HeaderRow = Header
