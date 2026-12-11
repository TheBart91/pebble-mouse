package it.bart.pebblemouse

import android.content.Context
import android.graphics.Canvas
import android.graphics.Color
import android.graphics.Paint
import android.graphics.Path
import android.view.View

/** Freccia del cursore. La punta è a ([tipPx], [tipPx]) dentro la view. */
class CursorView(context: Context) : View(context) {

    private val d = resources.displayMetrics.density
    val sizePx = (28 * d).toInt()
    val tipPx = 2 * d

    /** Arancione mentre si tiene premuto (trascinamento). */
    var dragging = false
        set(value) { field = value; invalidate() }

    private val arrow = Path().apply {
        moveTo(2 * d, 2 * d)
        lineTo(2 * d, 22 * d)
        lineTo(7 * d, 17.5f * d)
        lineTo(10.5f * d, 25.5f * d)
        lineTo(14 * d, 24 * d)
        lineTo(10.5f * d, 16 * d)
        lineTo(17 * d, 16 * d)
        close()
    }
    private val fill = Paint(Paint.ANTI_ALIAS_FLAG).apply { style = Paint.Style.FILL }
    private val stroke = Paint(Paint.ANTI_ALIAS_FLAG).apply {
        style = Paint.Style.STROKE
        strokeWidth = 1.5f * d
        strokeJoin = Paint.Join.ROUND
        color = Color.BLACK
    }

    override fun onMeasure(widthMeasureSpec: Int, heightMeasureSpec: Int) {
        setMeasuredDimension(sizePx, sizePx)
    }

    override fun onDraw(canvas: Canvas) {
        fill.color = if (dragging) Color.rgb(255, 152, 0) else Color.WHITE
        canvas.drawPath(arrow, fill)
        canvas.drawPath(arrow, stroke)
    }
}
