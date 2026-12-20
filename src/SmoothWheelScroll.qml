import QtQuick

// Silky, responsive inertial wheel & touchpad scrolling for Flickable, ListView, and GridView.
// Distinguishes precision touchpads from discrete mouse wheels via PointerDevice.TouchPad
// (avoiding Wayland's small mouse pixelDelta trap), accelerates cleanly on rapid wheel spins,
// stops immediately on scrollbar/touch drag, and snaps cleanly when reducedMotion is enabled.
WheelHandler {
    id: root

    required property Flickable flickable
    orientation: Qt.Vertical
    property real stepSize: 224
    // Increase discrete mouse travel without changing precision touchpad motion.
    property real mouseStepMultiplier: 1.5
    property int duration: 165
    property bool reducedMotion: backend ? backend.reducedMotion : false

    property real targetPos: 0
    property bool animatingScroll: false
    property double lastWheelMs: 0
    property int lastWheelDir: 0
    property int spinStreak: 0

    acceptedDevices: PointerDevice.Mouse | PointerDevice.TouchPad
    target: null

    readonly property bool isHorizontal: root.orientation === Qt.Horizontal

    function minPos() {
        return root.isHorizontal ? root.flickable.originX : root.flickable.originY
    }

    function maxPos() {
        if (root.isHorizontal)
            return root.flickable.originX + Math.max(0, root.flickable.contentWidth - root.flickable.width)
        return root.flickable.originY + Math.max(0, root.flickable.contentHeight - root.flickable.height)
    }

    function currentPos() {
        return root.isHorizontal ? root.flickable.contentX : root.flickable.contentY
    }

    function setPos(value) {
        if (root.isHorizontal)
            root.flickable.contentX = value
        else
            root.flickable.contentY = value
    }

    function clampPos(value) {
        return Math.max(minPos(), Math.min(maxPos(), value))
    }

    function cancel() {
        if (scrollAnim.running)
            scrollAnim.stop()
        root.animatingScroll = false
        root.spinStreak = 0
        root.targetPos = currentPos()
    }

    function scrollTo(value, customDuration) {
        const clamped = clampPos(value)
        root.targetPos = clamped
        if (root.reducedMotion || (customDuration !== undefined && customDuration <= 0)) {
            if (scrollAnim.running)
                scrollAnim.stop()
            root.animatingScroll = false
            setPos(clamped)
            return
        }
        scrollAnim.stop()
        scrollAnim.duration = customDuration !== undefined ? customDuration : root.duration
        scrollAnim.from = currentPos()
        scrollAnim.to = clamped
        root.animatingScroll = true
        scrollAnim.start()
    }

    readonly property Connections dragGuard: Connections {
        target: root.flickable
        function onDraggingChanged() {
            if (root.flickable.dragging)
                root.cancel()
        }
        function onFlickingChanged() {
            if (root.flickable.flicking)
                root.cancel()
        }
    }

    readonly property NumberAnimation scrollAnim: NumberAnimation {
        target: root.flickable
        property: root.isHorizontal ? "contentX" : "contentY"
        duration: root.duration
        easing.type: Easing.OutCubic
        onStopped: root.animatingScroll = false
    }

    onWheel: function(event) {
        if (!root.flickable) {
            event.accepted = false
            return
        }
        const lo = minPos()
        const hi = maxPos()
        if (hi <= lo + 0.5) {
            event.accepted = false
            return
        }

        const pixelRaw = root.isHorizontal
                         ? (event.pixelDelta.x !== 0 ? event.pixelDelta.x : event.pixelDelta.y)
                         : event.pixelDelta.y
        const angleRaw = root.isHorizontal
                         ? (event.angleDelta.x !== 0 ? event.angleDelta.x : event.angleDelta.y)
                         : event.angleDelta.y

        if (pixelRaw === 0 && angleRaw === 0) {
            event.accepted = false
            return
        }

        const isPrecisionTouchpad = Boolean(event.device && event.device.type === PointerDevice.TouchPad)
        let delta = 0
        if (isPrecisionTouchpad) {
            root.spinStreak = 0
            delta = pixelRaw !== 0 ? (pixelRaw * 1.45) : ((angleRaw / 120.0) * root.stepSize)
        } else {
            const rawNotches = angleRaw !== 0 ? (angleRaw / 120.0) : (pixelRaw / 24.0)
            const dir = rawNotches > 0 ? 1 : (rawNotches < 0 ? -1 : 0)
            const now = Date.now()
            if (dir !== 0 && dir === root.lastWheelDir && (now - root.lastWheelMs) < 140)
                root.spinStreak = Math.min(root.spinStreak + 1, 6)
            else
                root.spinStreak = 0
            root.lastWheelDir = dir
            root.lastWheelMs = now

            const accel = 1.0 + root.spinStreak * 0.20
            delta = rawNotches * root.stepSize * root.mouseStepMultiplier * accel
        }

        // Start from targetPos while a smooth glide is already active so rapid wheel notches
        // accumulate seamlessly; otherwise sync from the actual viewport position.
        const basePos = root.animatingScroll ? root.targetPos : currentPos()
        const nextPos = clampPos(basePos - delta)

        if (Math.abs(nextPos - currentPos()) < 0.25 && !root.animatingScroll) {
            event.accepted = false
            return
        }

        if (root.reducedMotion) {
            scrollAnim.stop()
            root.animatingScroll = false
            root.targetPos = nextPos
            setPos(nextPos)
        } else if (isPrecisionTouchpad) {
            // Precision touchpad: ultra-responsive short glide (70ms) for silk without lag.
            scrollTo(nextPos, 70)
        } else {
            // Discrete mouse wheel: snappy OutCubic deceleration.
            scrollTo(nextPos, root.duration)
        }
        event.accepted = true
    }
}
