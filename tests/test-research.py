"""Exercise the research shortcuts on real LaTeX output in an isolated project."""
from pathlib import Path
import shutil
import subprocess
import tempfile
from native_test import run_native

latex = shutil.which("pdflatex") or Path.home()/".local/share/TinyTeX/bin/universal-darwin/pdflatex"
with tempfile.TemporaryDirectory(prefix="sioyek research ") as tmp:
    root = Path(tmp)
    for stem, title in [("notes", "The spectral theorem"), ("exercises", "Orthogonal projections")]:
        source = root / (stem + ".tex")
        source.write_text(r"""\documentclass[11pt]{article}
\usepackage{amsmath,amssymb,hyperref}
\usepackage[margin=0.85in]{geometry}
\begin{document}
\begin{center}\huge """ + title + r"""\end{center}
\section{Self-adjoint operators}
Let $V$ be a finite-dimensional complex inner product space. We say that a linear map
$T:V\rightarrow V$ is self-adjoint when it agrees with its adjoint. Equivalently, for every pair of vectors we have
\begin{equation}
\langle Tv,w\rangle = \langle v,Tw\rangle.
\end{equation}
\subsection{Eigenvalues}
If $v$ is a unit eigenvector, taking the inner product with $v$ shows that its eigenvalue is real. Indeed, by conjugate symmetry,
\[
\lambda = \langle Tv,v\rangle = \langle v,Tv\rangle = \overline{\lambda}.
\]
\subsection{Invariant subspaces}
For an invariant subspace $W$ and a vector $u$ orthogonal to it, the image $Tu$ is also orthogonal to $W$. This follows immediately from the identity above.
\section{Orthogonal decomposition}
By induction on dimension there is an orthonormal basis of eigenvectors. Grouping these vectors by eigenvalue gives a direct sum of mutually orthogonal eigenspaces.
\[
V=\bigoplus_{\lambda\in\sigma(T)} E_\lambda,\qquad
T=\sum_{\lambda\in\sigma(T)}\lambda P_\lambda.
\]
Each projection is uniquely determined by the corresponding eigenspace. In particular the decomposition does not depend on the choice of basis.
\newpage
\section{Exercises}
\begin{enumerate}
\item Prove that two eigenvectors for distinct eigenvalues are orthogonal. What changes if the operator is normal but not self-adjoint?
\item Given an orthonormal basis $u_1,\ldots,u_k$ of $W$, verify the identity
\[
P_W x=\sum_{j=1}^k \langle x,u_j\rangle u_j.
\]
\item Show that $P_W$ minimizes the distance from $x$ to $W$ by expanding the squared norm of $x-w$.
\item Let $P,Q$ denote orthogonal projections. Give necessary and sufficient conditions for their product to be an orthogonal projection.
\end{enumerate}
\section{A worked example}
Consider the symmetric matrix
\[
A=\begin{pmatrix}2&1\\1&2\end{pmatrix}.
\]
Its characteristic polynomial factors as $(t-1)(t-3)$. Choosing unit eigenvectors gives
\[
A= \frac12\begin{pmatrix}1&-1\\-1&1\end{pmatrix}+
\frac32\begin{pmatrix}1&1\\1&1\end{pmatrix}.
\]
Check that each summand is a scalar multiple of an orthogonal projection.
\end{document}
""")
        for _ in range(2):
            subprocess.run([latex, "-interaction=batchmode", "-halt-on-error", "-synctex=1", source.name], cwd=root, check=True)
    # Removing the sentence frees enough room to pull the entire table onto
    # page one. The table and the text after it haven't been edited.
    for stem, sentence in [
        ("before", "This sentence is long enough to take up several lines in the paragraph and push the table onto the next page. "),
        ("after", ""),
    ]:
        source = root / (stem + ".tex")
        source.write_text(r"""\documentclass[12pt]{article}
\usepackage[textheight=380pt,textwidth=300pt]{geometry}
\begin{document}
\section*{Exercise 1}
Let all the agents agree on the values. """ + sentence + r"""Therefore, we can find an allocation by checking each partition and updating the current minimum.
\par\vspace{245pt}
\noindent\begin{tabular}{c|ccc}
Agent & First & Second & Third\\ \hline
A & 9 & 11 & 1\\
B & 7 & 9 & 11\\
C & 11 & 1 & 7
\end{tabular}
\par Consider the remaining bundles. All entries in the table have the same interpretation as before.
\par The rest of this solution continues on the next page. None of the subsequent calculations have changed.
\end{document}
""")
        subprocess.run([latex, "-interaction=batchmode", "-halt-on-error", source.name], cwd=root, check=True)
    run_native("test-research.cpp", arguments=[str(root/"notes.pdf")])
