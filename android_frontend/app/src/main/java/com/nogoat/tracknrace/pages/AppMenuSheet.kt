package com.nogoat.tracknrace.pages

import android.net.ConnectivityManager
import android.net.LinkProperties
import android.net.Network
import android.net.NetworkCapabilities
import android.net.NetworkRequest
import android.os.Handler
import android.os.Looper
import androidx.annotation.DrawableRes
import androidx.compose.foundation.background
import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.material3.ExperimentalMaterial3Api
import androidx.compose.material3.FilledTonalButton
import androidx.compose.material3.Icon
import androidx.compose.material3.ListItem
import com.nogoat.tracknrace.FileBColor
import com.nogoat.tracknrace.FileAColor
import androidx.compose.ui.unit.sp
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.withStyle
import androidx.compose.ui.text.buildAnnotatedString
import androidx.compose.ui.text.SpanStyle
import androidx.compose.material3.IconButton
import androidx.compose.material3.ListItemDefaults
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.ModalBottomSheet
import androidx.compose.material3.Surface
import androidx.compose.material3.Text
import androidx.compose.material3.rememberModalBottomSheetState
import androidx.compose.runtime.Composable
import androidx.compose.runtime.DisposableEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.rememberCoroutineScope
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.res.painterResource
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import com.nogoat.tracknrace.R
import java.net.Inet4Address
import java.net.NetworkInterface
import kotlinx.coroutines.launch

/** Where the app's data comes from now, as the menu sheet's card shows it. */
internal sealed interface MenuSource {
    /** A recording on this phone is playing. */
    data class Recording(val title: String) : MenuSource

    /** A paired desktop, and the link's state as the paired client reports it. */
    data class Desktop(val name: String, val state: String, val detail: String?) : MenuSource

    /** The game's UDP straight to this phone. */
    data object Direct : MenuSource

    /** Two recordings on one lap-synced timeline (the second-file comparison). */
    data class Comparing(val titleA: String, val dateA: String, val titleB: String, val dateB: String) : MenuSource
}

/** The driver the app shows, as the menu sheet's driver row reads it. */
internal class MenuDriver(
    val name: String,
    /** Whether the driver's telemetry is public only; null when the game has not said. */
    val restricted: Boolean?,
    /** Opens the driver picker; null where the desktop chooses the driver. */
    val onPick: (() -> Unit)?,
    /** With two files open: the file this driver is followed in, by its date and colour. */
    val fileDate: String? = null,
    val fileColor: Color = Color.Unspecified,
)

/**
 * The app bar's menu, as a bottom sheet: what feeds the app now, with the
 * one thing to do about it, then the app's other actions. Each action slides
 * the sheet away before it runs.
 */
@OptIn(ExperimentalMaterial3Api::class)
@Composable
internal fun AppMenuSheet(
    source: MenuSource,
    driver: MenuDriver?,
    onOpenRecordings: () -> Unit,
    onCloseRecording: () -> Unit,
    /** The driver followed in file B, with two files open. */
    secondDriver: MenuDriver? = null,
    /** While a recording plays: offered in Open recording's place. */
    onCompare: (() -> Unit)? = null,
    onCloseSecondary: () -> Unit = {},
    onSwapFiles: () -> Unit = {},
    onReconnect: () -> Unit,
    /** Starts Edit layout on the page behind the sheet; null where the page has none. */
    onEditLayout: (() -> Unit)?,
    onSettings: () -> Unit,
    onDismiss: () -> Unit,
) {
    val sheetState = rememberModalBottomSheetState(skipPartiallyExpanded = true)
    val scope = rememberCoroutineScope()
    fun close(then: () -> Unit) {
        scope.launch { sheetState.hide() }.invokeOnCompletion {
            onDismiss()
            then()
        }
    }

    ModalBottomSheet(onDismissRequest = onDismiss, sheetState = sheetState) {
        Column(Modifier.fillMaxWidth().padding(bottom = 16.dp)) {
            if (source is MenuSource.Comparing) {
                ComparingCard(
                    source,
                    onCloseA = { close(onCloseRecording) },
                    onCloseB = { close(onCloseSecondary) },
                    onSwap = { close(onSwapFiles) },
                    modifier = Modifier.padding(horizontal = 16.dp),
                )
            } else {
                SourceCard(
                    source,
                    onCloseRecording = { close(onCloseRecording) },
                    onReconnect = { close(onReconnect) },
                    modifier = Modifier.padding(horizontal = 16.dp),
                )
            }
            Spacer(Modifier.height(8.dp))
            // In label order: while a race file B leads, the compared file's driver (A) comes first.
            val drivers = if (com.nogoat.tracknrace.FilesSwap.swapped && secondDriver != null) listOf(secondDriver, driver) else listOf(driver, secondDriver)
            for (row in drivers) row?.let { DriverRow(it, it.onPick?.let { pick -> { close(pick) } }) }
            if (onCompare != null) {
                MenuRow(R.drawable.ic_view_split, "Compare with a recording", "Play a second session of this circuit beside it") { close(onCompare) }
            } else {
                MenuRow(R.drawable.ic_folder_open, "Open recording", "Play a session saved on this phone") { close(onOpenRecordings) }
            }
            onEditLayout?.let { edit -> MenuRow(R.drawable.ic_tune, "Edit layout", "Show or hide this page's charts") { close(edit) } }
            MenuRow(R.drawable.ic_settings, "Settings", "Source, pairing and recording") { close(onSettings) }
        }
    }
}

@Composable
private fun SourceCard(source: MenuSource, onCloseRecording: () -> Unit, onReconnect: () -> Unit, modifier: Modifier) {
    val colors = MaterialTheme.colorScheme
    val icon: Int
    val heading: String
    val title: String
    var status: String? = null
    var statusColor: Color = colors.onSurfaceVariant
    var dot = false
    var action: Pair<String, () -> Unit>? = null
    when (source) {
        is MenuSource.Recording -> {
            icon = R.drawable.ic_recording
            heading = "Playing recording"
            title = source.title
            action = "Close" to onCloseRecording
        }
        is MenuSource.Desktop -> {
            icon = R.drawable.ic_desktop
            heading = "Paired desktop"
            title = source.name.ifEmpty { "Desktop" }
            dot = true
            when (source.state) {
                "connected" -> {
                    status = "Connected"
                    statusColor = colors.primary
                }
                "connecting", "reconnecting", "starting" -> {
                    status = if (source.state == "reconnecting") "Reconnecting…" else "Connecting…"
                    statusColor = colors.tertiary
                }
                else -> {
                    status = source.detail ?: "Disconnected"
                    statusColor = colors.error
                    action = "Reconnect" to onReconnect
                }
            }
        }
        is MenuSource.Comparing -> return
        MenuSource.Direct -> {
            icon = R.drawable.ic_sensors
            heading = "Live"
            // The address the game's UDP telemetry setting needs.
            title = listOf("Direct UDP").plus(rememberDeviceAddresses()).joinToString(" · ")
            status = "From the game on this network"
        }
    }

    Surface(modifier.fillMaxWidth(), shape = MaterialTheme.shapes.large, color = colors.surfaceContainerHigh) {
        Row(
            Modifier.padding(start = 16.dp, end = 12.dp, top = 14.dp, bottom = 14.dp),
            verticalAlignment = Alignment.CenterVertically,
            horizontalArrangement = Arrangement.spacedBy(14.dp),
        ) {
            Box(
                Modifier.size(44.dp).background(colors.primaryContainer, CircleShape),
                contentAlignment = Alignment.Center,
            ) {
                Icon(painterResource(icon), contentDescription = null, tint = colors.onPrimaryContainer)
            }
            Column(Modifier.weight(1f)) {
                Text(
                    heading.uppercase(),
                    style = MaterialTheme.typography.labelSmall,
                    color = colors.onSurfaceVariant,
                )
                Text(
                    title,
                    style = MaterialTheme.typography.titleMedium,
                    color = colors.onSurface,
                    maxLines = 2,
                    overflow = TextOverflow.Ellipsis,
                )
                status?.let {
                    Row(verticalAlignment = Alignment.CenterVertically) {
                        if (dot) {
                            Box(Modifier.size(8.dp).background(statusColor, CircleShape))
                            Spacer(Modifier.size(6.dp))
                        }
                        Text(
                            it,
                            style = MaterialTheme.typography.bodySmall,
                            color = if (dot) statusColor else colors.onSurfaceVariant,
                            maxLines = 1,
                            overflow = TextOverflow.Ellipsis,
                        )
                    }
                }
            }
            action?.let { (label, onClick) ->
                FilledTonalButton(onClick = onClick) { Text(label) }
            }
        }
    }
}

/**
 * Files 4: with two recordings open, the card names both, each by its date in
 * its file's colour with its own Close, and swaps them.
 */
@Composable
private fun ComparingCard(
    source: MenuSource.Comparing,
    onCloseA: () -> Unit,
    onCloseB: () -> Unit,
    onSwap: () -> Unit,
    modifier: Modifier,
) {
    val colors = MaterialTheme.colorScheme
    Surface(modifier.fillMaxWidth(), shape = MaterialTheme.shapes.large, color = colors.surfaceContainerHigh) {
        Column(Modifier.padding(start = 16.dp, end = 12.dp, top = 14.dp, bottom = 14.dp)) {
            Row(verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(14.dp)) {
                Box(
                    Modifier.size(44.dp).background(colors.primaryContainer, CircleShape),
                    contentAlignment = Alignment.Center,
                ) {
                    Icon(painterResource(R.drawable.ic_view_split), contentDescription = null, tint = colors.onPrimaryContainer)
                }
                Text(
                    "COMPARING RECORDINGS",
                    modifier = Modifier.weight(1f),
                    style = MaterialTheme.typography.labelSmall,
                    color = colors.onSurfaceVariant,
                )
                IconButton(onClick = onSwap) {
                    Icon(painterResource(R.drawable.ic_swap_horiz), contentDescription = "Swap the files", tint = colors.onSurfaceVariant)
                }
            }
            // In label order: while a race file B leads, the compared file (A) comes first.
            if (com.nogoat.tracknrace.FilesSwap.swapped) {
                ComparingFile(source.dateB, FileBColor, source.titleB, onCloseB)
                ComparingFile(source.dateA, FileAColor, source.titleA, onCloseA)
            } else {
                ComparingFile(source.dateA, FileAColor, source.titleA, onCloseA)
                ComparingFile(source.dateB, FileBColor, source.titleB, onCloseB)
            }
        }
    }
}

@Composable
private fun ComparingFile(date: String, color: Color, title: String, onClose: () -> Unit) {
    Row(Modifier.fillMaxWidth().padding(top = 10.dp), verticalAlignment = Alignment.CenterVertically) {
        Column(Modifier.weight(1f)) {
            Text(date, style = MaterialTheme.typography.labelLarge, color = color, maxLines = 1)
            Text(
                title,
                style = MaterialTheme.typography.titleMedium,
                color = MaterialTheme.colorScheme.onSurface,
                maxLines = 1,
                overflow = TextOverflow.Ellipsis,
            )
        }
        FilledTonalButton(onClick = onClose) { Text("Close") }
    }
}

@Composable
private fun MenuRow(@DrawableRes icon: Int, title: String, supporting: String, onClick: () -> Unit) {
    ListItem(
        headlineContent = { Text(title) },
        supportingContent = { Text(supporting) },
        leadingContent = { Icon(painterResource(icon), contentDescription = null) },
        colors = ListItemDefaults.colors(containerColor = Color.Transparent),
        modifier = Modifier.clickable(onClick = onClick).padding(horizontal = 8.dp),
    )
}

/**
 * The driver the app shows, with the desktop driver selector's wording for
 * their telemetry access. Picks another driver in a recording; paired, the
 * desktop chooses.
 */
@Composable
private fun DriverRow(driver: MenuDriver, onPick: (() -> Unit)?) {
    val access = when (driver.restricted) {
        true -> "Public data only"
        null -> "Telemetry access unknown"
        false -> null
    }
    val supporting = listOfNotNull(access, if (onPick == null) "Chosen on the desktop" else null).joinToString(" · ")
    ListItem(
        overlineContent = { Text("Driver") },
        headlineContent = {
            Text(
                buildAnnotatedString {
                    append(driver.name)
                    driver.fileDate?.let { date ->
                        append("  ")
                        withStyle(SpanStyle(color = driver.fileColor, fontWeight = FontWeight.Medium, fontSize = 13.sp)) { append(date) }
                    }
                },
                maxLines = 1,
                overflow = TextOverflow.Ellipsis,
            )
        },
        supportingContent = if (supporting.isEmpty()) null else {
            { Text(supporting) }
        },
        leadingContent = { Icon(painterResource(R.drawable.ic_person), contentDescription = null) },
        trailingContent = if (onPick == null) null else {
            { Icon(painterResource(R.drawable.ic_chevron_right), contentDescription = "Change driver") }
        },
        colors = ListItemDefaults.colors(containerColor = Color.Transparent),
        modifier = (if (onPick != null) Modifier.clickable(onClick = onPick) else Modifier).padding(horizontal = 8.dp),
    )
}

/**
 * This device's IPv4 LAN addresses (Wi-Fi, Ethernet, or its own hotspot), refreshed whenever
 * a network comes, goes, or changes address. Interfaces are read directly so a hotspot the
 * phone is hosting shows up too; ConnectivityManager doesn't report that one.
 */
@Composable
internal fun rememberDeviceAddresses(): List<String> {
    val context = LocalContext.current
    var addresses by remember { mutableStateOf(deviceAddresses()) }
    DisposableEffect(context) {
        val connectivity = context.getSystemService(ConnectivityManager::class.java)
        val callback = object : ConnectivityManager.NetworkCallback() {
            override fun onAvailable(network: Network) { addresses = deviceAddresses() }
            override fun onLost(network: Network) { addresses = deviceAddresses() }
            override fun onLinkPropertiesChanged(network: Network, linkProperties: LinkProperties) {
                addresses = deviceAddresses()
            }
        }
        val request = NetworkRequest.Builder()
            .removeCapability(NetworkCapabilities.NET_CAPABILITY_INTERNET)
            .build()
        val registered = runCatching {
            connectivity.registerNetworkCallback(request, callback, Handler(Looper.getMainLooper()))
        }.isSuccess
        onDispose { if (registered) connectivity.unregisterNetworkCallback(callback) }
    }
    return addresses
}

private val CellularPrefixes = listOf("rmnet", "ccmni", "pdp", "v4-rmnet")

private fun deviceAddresses(): List<String> = runCatching {
    NetworkInterface.getNetworkInterfaces().toList()
        // Mobile data interfaces can carry private addresses too; the game can't reach those.
        .filter { it.isUp && !it.isLoopback && CellularPrefixes.none { prefix -> it.name.startsWith(prefix) } }
        .flatMap { it.inetAddresses.toList() }
        .filter { it is Inet4Address && it.isSiteLocalAddress }
        .mapNotNull { it.hostAddress }
        .distinct()
}.getOrDefault(emptyList())
