import QtQuick 2.12

Canvas {
    id: ship
    property color accent: "#67edce"
    onAccentChanged: requestPaint()
    onPaint: {
        var ctx = getContext("2d")
        ctx.reset()
        ctx.scale(width/160, height/100)
        function shape(color, points) {
            ctx.fillStyle = color
            ctx.beginPath()
            ctx.moveTo(points[0], points[1])
            for (var i=2; i<points.length; i+=2) ctx.lineTo(points[i], points[i+1])
            ctx.closePath()
            ctx.fill()
        }
        for (var side=0; side<2; side++) {
            ctx.save()
            if (side) { ctx.translate(0,100); ctx.scale(1,-1) }
            shape(ship.accent, [0,50,47,42,48,50])
            shape("#fbffff", [21,50,48,46,50,50])
            shape("#536893", [30,4,111,39,58,46])
            shape("#d6e3fb", [30,4,93,31,68,31])
            shape(ship.accent, [31,5,62,18,48,19])
            shape("#27395c", [35,27,88,32,123,49,45,46])
            shape(ship.accent, [4,31,41,30,44,36])
            shape("#b0c4e6", [35,27,82,31,56,36,38,36])
            shape(side ? "#8198c1" : "#eef6ff", [42,50,67,35,98,35,158,50])
            shape("#172842", [72,50,87,39,103,40,129,50])
            shape(ship.accent, [86,50,95,42,105,44,120,50])
            ctx.restore()
        }
    }
}
