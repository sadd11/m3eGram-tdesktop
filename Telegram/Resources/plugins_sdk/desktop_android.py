"""Supported Android UI calls backed by WafGram's desktop UI API."""

import ui


class Toast:
    LENGTH_SHORT = 0
    LENGTH_LONG = 1

    def __init__(self, text):
        self._text = str(text)

    @classmethod
    def makeText(cls, context, text, duration):
        return cls(text)

    def show(self):
        ui.show_toast(self._text)


class AlertDialog:
    class Builder:
        def __init__(self, context):
            self._title = ""
            self._message = ""
            self._positive = None
            self._negative = None

        def setTitle(self, title):
            self._title = str(title)
            return self

        def setMessage(self, text):
            self._message = str(text)
            return self

        def setPositiveButton(self, text, listener):
            self._positive = (str(text), listener)
            return self

        def setNegativeButton(self, text, listener):
            self._negative = (str(text), listener)
            return self

        def create(self):
            return self

        def show(self):
            positive = self._positive
            negative = self._negative
            if positive is None and negative is None:
                ui.show_alert(self._message, self._title)
                return self

            def finished(result, error):
                if error:
                    return
                button = positive if result else negative
                if button and button[1] is not None:
                    listener = button[1]
                    if callable(listener):
                        listener(self, -1 if result else -2)
                    else:
                        listener.onClick(self, -1 if result else -2)

            ui._call_async("ui.showConfirm", {
                "text": self._message,
                "title": self._title,
                "confirmText": positive[0] if positive else "",
                "cancelText": negative[0] if negative else "",
            }, finished)
            return self
