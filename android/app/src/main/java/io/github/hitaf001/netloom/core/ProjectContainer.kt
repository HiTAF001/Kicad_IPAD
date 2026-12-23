// Netloom - PCB design for Android
// Copyright (C) 2026 Fatih Yenigün. Licensed under the GNU GPL v3 or later.
//
// A project in one file (.netloom): a zip with the files of the KiCad project as they are. It is
// unpacked into a folder of the app's own, everything works on that folder like on any project
// folder, and every save packs it into the one file again. Matches `App/ProjectFile.swift`.

package io.github.hitaf001.netloom.core

import android.content.Context
import android.net.Uri
import io.github.hitaf001.netloom.tr
import java.io.File
import java.io.IOException
import java.text.SimpleDateFormat
import java.util.Date
import java.util.Locale
import java.util.UUID

/** The files of a project as one, and back (archive.cpp in the core). */
object ProjectArchive {
    private const val MAX_BYTES = 512L * 1024L * 1024L
    private const val MAX_FOLDERS = 400

    fun isZip(data: ByteArray): Boolean = NativeCore.dataIsZip(data)

    fun unpack(data: ByteArray): List<NamedFile> = named(NativeCore.projectUnpack(data))

    /** The files of a project from scratch: settings, an empty schematic and an empty board. */
    fun newProject(name: String, fallback: String): List<NamedFile> = named(NativeCore.projectNew(name, fallback))

    /** The empty board that a project with only its schematic still needs, named as KiCad looks for it. */
    fun newBoard(files: List<NamedFile>): NamedFile = named(NativeCore.projectNewBoard(names(files), datas(files))).first()

    private fun named(flat: Array<Any>): List<NamedFile> =
        List(flat.size / 2) { i -> NamedFile(name = flat[i * 2] as String, data = flat[i * 2 + 1] as ByteArray) }

    fun pack(files: List<NamedFile>): ByteArray {
        val date = SimpleDateFormat("yyyy-MM-dd'T'HH:mm:ss", Locale.US).format(Date())
        return NativeCore.projectPack(names(files), datas(files), date)
    }

    /** What KiCad would miss in these files, one sentence each. */
    fun problems(files: List<NamedFile>): List<String> =
        NativeCore.projectCheck(names(files), datas(files)).lines().filter { it.isNotBlank() }

    /** Every file of a project folder; what KiCad and the system leave behind stays out. */
    fun filesIn(context: Context, treeUri: Uri, folder: Uri): List<NamedFile> {
        val files = ArrayList<NamedFile>()
        val folders = ArrayDeque(listOf(folder to ""))
        var listed = 0
        var total = 0L

        while (folders.isNotEmpty()) {
            val (dir, prefix) = folders.removeFirst()
            listed += 1
            // part of a project must not pass for all of it
            if (listed > MAX_FOLDERS) throw NetloomException(context.tr("The selected files are too large."))
            val children = try {
                SafTree.children(context, treeUri, dir)
            } catch (_: Exception) {
                throw NetloomException(context.tr("The folder could not be read."))
            }

            for (child in children.sortedBy { it.name }) {
                if (child.isFolder) {
                    if (!child.name.endsWith("-backups")) folders.addLast(child.uri to "$prefix${child.name}/")
                    continue
                }
                if (isLeftover(child.name)) continue

                val data = FileReader.readOrNull(context, child.uri, MAX_BYTES - total)
                    ?: throw NetloomException(context.tr("The file could not be read."))
                total += data.size
                files.add(NamedFile(name = prefix + child.name, data = data))
            }
        }
        return files
    }

    internal fun isLeftover(name: String): Boolean =
        name.endsWith(".lck") || name == "fp-info-cache" || name.endsWith("." + ProjectContainer.EXTENSION)

    private fun names(files: List<NamedFile>) = Array(files.size) { files[it].name }
    private fun datas(files: List<NamedFile>) = Array(files.size) { files[it].data }
}

/** An open project file and the folder it is worked on in. */
class ProjectContainer private constructor(
    /** The file it is saved to; null for a zip from KiCad, which gets a file of its own when it is saved. */
    val uri: Uri?,
    val name: String,
    /** The name of its folder below the working folders. */
    val work: String,
    private val folder: File,
) {
    val folderUri: Uri get() = Uri.fromFile(folder)

    /** Writes the file anew from everything in the working folder. Nothing to do for one without a place. */
    fun write(context: Context) {
        val target = uri ?: return
        FileWriter.write(context, target, ProjectArchive.pack(ProjectArchive.filesIn(context, folderUri, folderUri)))
    }

    fun removeFolder() {
        folder.deleteRecursively()
    }

    companion object {
        const val EXTENSION = "netloom"

        private fun root(context: Context) = File(context.filesDir, "work")

        fun isProjectFile(name: String): Boolean = name.lowercase(Locale.ROOT).endsWith(".$EXTENSION")

        /** Unpacks a file into a new working folder. */
        fun unpack(context: Context, data: ByteArray, uri: Uri?, name: String): ProjectContainer =
            create(context, ProjectArchive.unpack(data), uri, name)

        /** A project from scratch; it gets a file of its own when it is saved. */
        fun newProject(context: Context, typed: String): ProjectContainer {
            val files = ProjectArchive.newProject(typed, context.tr("Project"))
            return create(context, files, null, ProjectFiles.fileStem(files.first().name))
        }

        private fun create(context: Context, files: List<NamedFile>, uri: Uri?, name: String): ProjectContainer {
            val work = UUID.randomUUID().toString()
            val folder = File(root(context), work)

            try {
                write(files, folder)
            } catch (e: Exception) {
                folder.deleteRecursively()
                throw e
            }
            return ProjectContainer(uri, name, work, folder)
        }

        /** The files below [folder], which nothing leaves. */
        internal fun write(files: List<NamedFile>, folder: File) {
            val inside = folder.canonicalPath + File.separator

            for (file in files) {
                val place = File(folder, file.name)
                if (!place.canonicalPath.startsWith(inside)) throw IOException("outside the project: ${file.name}")
                place.parentFile?.mkdirs()
                place.writeBytes(file.data)
            }
        }

        /** The working folder of an earlier session; null when it is gone. */
        fun existing(context: Context, work: String, uri: Uri?, name: String): ProjectContainer? {
            if (runCatching { UUID.fromString(work) }.isFailure) return null
            val folder = File(root(context), work)
            return if (folder.isDirectory) ProjectContainer(uri, name, work, folder) else null
        }

        /** Removes working folders from before [time] that nothing refers to any more. */
        fun removeOthers(context: Context, wanted: Set<String>, time: Long) {
            for (dir in root(context).listFiles().orEmpty()) {
                if (dir.name !in wanted && dir.lastModified() < time) dir.deleteRecursively()
            }
        }
    }
}
