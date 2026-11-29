package com.manojanasuri16.retrosync.engine

/** Pure sizing logic for the pairing QR (kept in the engine so it is unit tested on the JVM). */
object QrLayout {
    const val QUIET = 4
    const val MAX_QR_NAME = 12
    /** Fraction of the card width used per "QR size" step (0 = Smaller .. 3 = Larger). */
    val STEPS = floatArrayOf(0.6f, 0.75f, 0.9f, 1.0f)
    const val DEFAULT_STEP = 2

    /** Whole pixels per module so (modules + 2*quiet) * result <= availablePx; never below 1. */
    fun moduleSize(availablePx: Int, modules: Int, quiet: Int = QUIET): Int {
        val n = modules + 2 * quiet
        if (n <= 0) return 1
        return (availablePx / n).coerceAtLeast(1)
    }

    /** Total square side in pixels (incl. quiet zone) for a given module size. */
    fun side(modules: Int, cell: Int, quiet: Int = QUIET) = (modules + 2 * quiet) * cell

    /** Whole-pixel offset that centres [side] inside [avail] (>= 0). */
    fun offset(avail: Int, side: Int) = ((avail - side) / 2).coerceAtLeast(0)

    fun stepFraction(step: Int) = STEPS[step.coerceIn(0, STEPS.size - 1)]

    /** Width in pixels available for the QR at a size step. */
    fun widthForStep(fullPx: Int, step: Int, matchNokia: Boolean): Int =
        if (matchNokia) fullPx else (fullPx * stepFraction(step)).toInt()

    /** Name shortened for the QR only (the payload stays valid for the strict parser). */
    fun shortName(sanitized: String): String = sanitized.take(MAX_QR_NAME).trim().ifEmpty { "Android" }
}
